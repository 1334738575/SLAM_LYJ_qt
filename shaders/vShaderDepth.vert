#version 330 core
layout(location = 0) in vec3 aPos;

uniform mat4 model;
uniform vec2 cameraSize;
uniform float cameraParameters[8];
uniform int cameraModel;

out float cameraZ;

void main(){
    vec4 Pc = model * vec4(aPos, 1.0);
    cameraZ = Pc.z;

    vec2 normalized = Pc.xy / max(abs(Pc.z), 1e-9);
    if (cameraModel == 1)
    {
        float radius = length(normalized);
        if (radius > 1e-12)
        {
            float theta = atan(radius);
            float theta2 = theta * theta;
            float theta4 = theta2 * theta2;
            float theta6 = theta4 * theta2;
            float theta8 = theta4 * theta4;
            float thetaDistorted = theta * (1.0 + cameraParameters[4] * theta2
                + cameraParameters[5] * theta4 + cameraParameters[6] * theta6
                + cameraParameters[7] * theta8);
            normalized *= thetaDistorted / radius;
        }
        else
        {
            normalized = vec2(0.0);
        }
    }

    vec2 pixel = vec2(cameraParameters[0], cameraParameters[1]) * normalized
        + vec2(cameraParameters[2], cameraParameters[3]);
    vec2 uv = pixel / max(cameraSize, vec2(1e-6));

    // 用固定近远平面把相机 z 映射到 NDC，深度测试只用于选出最近的表面。
    const float nearPlane = 0.005;
    const float farPlane = 1000.0;
    float zNdc = (Pc.z - nearPlane) / (farPlane - nearPlane) * 2.0 - 1.0;
    gl_Position = vec4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, zNdc, 1.0);
}
