#version 460 core

precision highp float;

layout(location = 0) in vec2 Offset;
layout(location = 1) in uvec2 TextureFrame;
layout(location = 2) in vec4 ColorIn;
layout(location = 3) in uvec2 FrameSize;
layout(location = 4) in vec4 Rotation;
layout(location = 5) in uvec4 MaterialIndices;

layout(location = 0) out mediump vec4 Color;
layout(location = 1) out mediump vec3 UV;
layout(location = 2) out flat mediump uint TextureIndex;

out gl_PerVertex {
    vec4 gl_Position;
    float gl_ClipDistance[4];
};

const vec2 Vertices[4] = vec2[4](vec2(0.0, 0.0), vec2(1.0, 0.0), vec2(0.0, 1.0), vec2(1.0, 1.0));

layout(set = 0, binding = 1) uniform GlobalUniformBuffer {
    vec2 InvScreenSize;
    vec2 Padding;
    ivec4 Scissors[16];
} globalUBO;

void main() {
  vec2 position = Vertices[gl_VertexIndex];
  UV.xy = position;
  UV.z = TextureFrame.y;
  
  mat2 rot = mat2(Rotation.x, Rotation.y, Rotation.z, Rotation.w);
  position = rot * (position-0.5);
  position += 0.5;

  position *= vec2(FrameSize);
  position += Offset;

  // left, top, width, height in design pixels. Hardware clips the triangles against these planes.
  vec4 scissor = vec4(globalUBO.Scissors[MaterialIndices.x]);
  gl_ClipDistance[0] = position.x - scissor.x;
  gl_ClipDistance[1] = (scissor.x + scissor.z) - position.x;
  gl_ClipDistance[2] = position.y - scissor.y;
  gl_ClipDistance[3] = (scissor.y + scissor.w) - position.y;

  // from pixel coords to -1to1
  vec2 pos = (position * vec2(2.0) * globalUBO.InvScreenSize) - vec2(1.0);
  gl_Position = vec4(pos.x, pos.y, 0.0, 1.0);

  Color = ColorIn;
  TextureIndex = TextureFrame.x;
}