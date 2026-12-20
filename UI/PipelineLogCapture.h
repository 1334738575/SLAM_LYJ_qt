#pragma once

#include <functional>
#include <iostream>
#include <mutex>
#include <streambuf>
#include <string>
#include <utility>

namespace FASTSFM_UI
{
    // Captures std::cout / std::cerr output produced by the existing
    // library code and forwards complete lines to the UI log.
    class PipelineLogCapture : public std::streambuf
    {
    public:
        using Sink = std::function<void(const std::string &)>;

        explicit PipelineLogCapture(Sink sink) : sink_(std::move(sink))
        {
            std::cout.flush();
            std::cerr.flush();
            old_cout_ = std::cout.rdbuf(this);
            old_cerr_ = std::cerr.rdbuf(this);
        }

        ~PipelineLogCapture() override
        {
            std::cout.rdbuf(old_cout_);
            std::cerr.rdbuf(old_cerr_);
            sync();
        }

    protected:
        int_type overflow(int_type character) override
        {
            if (character == traits_type::eof())
                return traits_type::not_eof(character);
            std::lock_guard<std::mutex> lock(mutex_);
            if (character == '\n')
                flushLocked();
            else
                buffer_.push_back(static_cast<char>(character));
            return character;
        }

        std::streamsize xsputn(const char *data, std::streamsize size) override
        {
            std::lock_guard<std::mutex> lock(mutex_);
            buffer_.append(data, static_cast<size_t>(size));
            size_t newline = buffer_.find('\n');
            while (newline != std::string::npos)
            {
                emitLine(buffer_.substr(0, newline));
                buffer_.erase(0, newline + 1);
                newline = buffer_.find('\n');
            }
            return size;
        }

        int sync() override
        {
            std::lock_guard<std::mutex> lock(mutex_);
            flushLocked();
            return 0;
        }

    private:
        void flushLocked()
        {
            if (!buffer_.empty())
            {
                emitLine(buffer_);
                buffer_.clear();
            }
        }

        void emitLine(const std::string &line)
        {
            if (line.empty() || sink_ == nullptr)
                return;
            // Trim carriage returns coming from Windows console output.
            std::string cleaned = line;
            if (!cleaned.empty() && cleaned.back() == '\r')
                cleaned.pop_back();
            if (!cleaned.empty())
                sink_(cleaned);
        }

        std::streambuf* old_cout_;
        std::streambuf* old_cerr_;
        Sink sink_;
        std::mutex mutex_;
        std::string buffer_;
    };
}
