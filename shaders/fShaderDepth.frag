#version 330 core
in float cameraZ;
layout(location = 0) out float outDepth;

void main(){
    if (cameraZ <= 0.0)
        discard;
    outDepth = cameraZ;
}
