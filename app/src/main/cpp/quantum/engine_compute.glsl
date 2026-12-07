layout(local_size_x=128) in;

#ifdef QUBITICA_VULKAN_ENGINE
layout(set=0, binding=0, std430) buffer Storage { uint words[]; };
layout(push_constant) uniform Command { uint mode; uint a; uint b; uint c; uint count; uint offset; } command;
#define MODE command.mode
#define A command.a
#define B command.b
#define C command.c
#define COUNT command.count
#define OFFSET command.offset
#else
layout(binding=0, std430) buffer Storage { uint words[]; };
uniform highp uvec4 parameters;
uniform highp uvec2 bounds;
#define MODE parameters.x
#define A parameters.y
#define B parameters.z
#define C parameters.w
#define COUNT bounds.x
#define OFFSET bounds.y
#endif

vec2 readComplex(uint index) {
    return vec2(uintBitsToFloat(words[2u * index]), uintBitsToFloat(words[2u * index + 1u]));
}

void writeComplex(uint index, vec2 value) {
    words[2u * index] = floatBitsToUint(value.x);
    words[2u * index + 1u] = floatBitsToUint(value.y);
}

vec2 multiply(vec2 a, vec2 b) {
    return vec2(a.x * b.x - a.y * b.y, a.x * b.y + a.y * b.x);
}

uint insertZero(uint index, uint mask) {
    uint low = mask - 1u;
    return (index & low) | ((index & ~low) << 1u);
}

uint bitAt(uint offset, uint wire) {
    return (words[offset + wire / 32u] >> (wire % 32u)) & 1u;
}

void toggleBit(uint offset, uint wire, uint enabled) {
    words[offset + wire / 32u] ^= enabled << (wire % 32u);
}

void main() {
    uint index = gl_GlobalInvocationID.x;
    if (index >= COUNT) return;
    if (MODE == 0u) {
        // MPS block transform: output starts after the input, coefficients follow the output.
        uint row = (index / B) % A;
        uint base = (index / (A * B)) * (A * B) + index % B;
        vec2 sum = vec2(0);
        for (uint inBit = 0u; inBit < A; ++inBit)
            sum += multiply(readComplex(OFFSET + row * A + inBit), readComplex(base + inBit * B));
        writeComplex(C + index, sum);
    } else if (MODE == 2u) {
        // One invocation owns a packed tableau row and executes the lowered Clifford tape.
        uint xOffset = index * (2u * A + 1u);
        uint zOffset = xOffset + A;
        uint phase = words[zOffset + A];
        for (uint i = 0u; i < C; ++i) {
            uint instruction = B + 3u * i;
            uint kind = words[instruction];
            uint first = words[instruction + 1u];
            uint second = words[instruction + 2u];
            uint x = bitAt(xOffset, first);
            uint z = bitAt(zOffset, first);
            switch (kind) {
                case 0u:
                    toggleBit(xOffset, first, x ^ z);
                    toggleBit(zOffset, first, x ^ z);
                    phase += 2u * (x & z);
                    break;
                case 1u: case 2u:
                    toggleBit(zOffset, first, x);
                    phase += (kind == 1u ? 1u : 3u) * x;
                    break;
                case 3u: phase += 2u * z; break;
                case 4u: phase += 2u * (x ^ z); break;
                case 5u: phase += 2u * x; break;
                case 6u:
                    toggleBit(xOffset, second, x);
                    toggleBit(zOffset, first, bitAt(zOffset, second));
                    break;
            }
        }
        words[zOffset + A] = phase & 3u;
    } else {
        // Row-major density matrix: masked U or conjugate(U) on one side of rho.
        uint width = B == 0u ? 2u : 4u;
        uint base = B == 0u ? insertZero(index, A)
                           : insertZero(insertZero(index, min(A, B)), max(A, B));
        if ((base & C) != C) return;
        uint indices[4] = uint[4](base, base | A, base | B, base | A | B);
        vec2 inputValues[4];
        for (uint col = 0u; col < width; ++col) inputValues[col] = readComplex(indices[col]);
        for (uint row = 0u; row < width; ++row) {
            vec2 sum = vec2(0);
            for (uint col = 0u; col < width; ++col) {
                vec2 coefficient = readComplex(OFFSET + row * width + col);
                if (MODE == 3u) coefficient.y = -coefficient.y;
                sum += multiply(coefficient, inputValues[col]);
            }
            writeComplex(indices[row], sum);
        }
    }
}
