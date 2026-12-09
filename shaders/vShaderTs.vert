#version 330 core
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec2 pValid;
uniform mat4 model;
uniform mat4 view;
uniform mat4 projection;

// 传递到片元着色器的相机坐标（屏幕空间插值后再做鱼眼/针孔投影，
// 避免“逐顶点 UV + 屏幕空间插值”在大三角形上产生的纹理漂移）。
out vec3 cameraPoint;

void main(){
    vec4 Pw = vec4(aPos, 1.0);
    gl_Position = projection * view * Pw;
    vec4 Pc = model * Pw;
    cameraPoint = (pValid[0] > 0.0) ? Pc.xyz : vec3(0.0, 0.0, -1.0);
}
