#version 330 core
in vec3 cameraPoint;
layout (location = 0) out vec4 FragColor;
layout (location = 1) out uvec4 faceId;

uniform sampler2D ourTexture;
uniform sampler2D depthTexture;
uniform int hasDepth;
uniform vec2 cameraSize;
uniform float cameraParameters[8];
uniform int cameraModel;

vec2 projectPoint(vec3 point)
{
    vec2 normalized = point.xy / point.z;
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
    return vec2(cameraParameters[0], cameraParameters[1]) * normalized
        + vec2(cameraParameters[2], cameraParameters[3]);
}

void main(){
    vec2 texcoord = vec2(-1.0);
    if (cameraPoint.z > 0.0 && cameraSize.x > 0.0 && cameraSize.y > 0.0)
    {
        vec2 uv = projectPoint(cameraPoint) / cameraSize;
        if (uv.x >= 0.0 && uv.x < 1.0 && uv.y >= 0.0 && uv.y < 1.0)
            texcoord = vec2(uv.x, 1.0 - uv.y);
    }

    if (texcoord.x < 0.0 || texcoord.y < 0.0)
    {
        // 当前帧相机没有覆盖/看到这块区域：显示为中性灰，而不是把前景纹理穿透过来。
        FragColor = vec4(0.22f, 0.24f, 0.28f, 1.0f);
        faceId = uvec4(0);
        return;
    }

    // 当前图像相机视角下的遮挡测试：如果当前片元比该视角最近表面更远，
    // 说明它被前景挡住了，不能再采样前景图像。
    if (hasDepth == 1)
    {
        float sceneDepth = texture(depthTexture, texcoord).r;
        if (sceneDepth > 0.0)
        {
            float tolerance = max(0.01, sceneDepth * 0.02);
            if (cameraPoint.z > sceneDepth + tolerance)
            {
                FragColor = vec4(0.22f, 0.24f, 0.28f, 1.0f);
                faceId = uvec4(0);
                return;
            }
        }
    }

    FragColor = vec4(texture(ourTexture, texcoord).rgb, 1.0);
    faceId = uvec4(
        ((gl_PrimitiveID >> 24) & 0xFF) + 1,
        (gl_PrimitiveID >> 16) & 0xFF,
        (gl_PrimitiveID >> 8)  & 0xFF,
        gl_PrimitiveID         & 0xFF
    );
}
