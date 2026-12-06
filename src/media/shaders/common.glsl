// The layout every kernel of the GPU path shares (media::gpu::Chain in gpu.cpp): one set of bindings, so that one
// layout makes all the pipelines. Included at the top of each kernel; `size` is the result's width and height, `p` the
// step's parameters (Chain::Data::Node::params, four floats to an element).
//
// The kernels are also baked into HLSL for Direct3D 11, whose compiler cannot write a vector's or local array's element
// chosen by a loop's index (v[i] = ...) unless it can unroll the loop: write the components one by one (correct.comp),
// and reading so is fine. Only CI's Windows job compiles HLSL.
layout(local_size_x = 16, local_size_y = 16) in;
layout(std140, binding = 0) uniform Params {
    ivec4 size;
    vec4 p[255];
};
layout(binding = 1) uniform sampler2D a;     // the first picture (a dummy when the kernel has none)
layout(binding = 2) uniform sampler2D b;     // the second
layout(binding = 3) uniform sampler2D table; // curves, LUTs: RGBA rows
layout(binding = 4, rgba32f) uniform writeonly image2D result;
