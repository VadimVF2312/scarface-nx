#pragma once
// GLSL -> SPIR-V for the Switch build. The Android build calls shaderc; devkitPro has no shaderc package, so the
// NRO links the glslang libraries built for devkitA64 (third_party/glslang) and goes through glslang's C++ API.
#include <cstdint>
#include <string>
#include <vector>

namespace switch_vk {

// Compiles one Vulkan GLSL 450 stage. Returns false and fills `error` with glslang's info log when compilation or
// linking fails; `spirv` then holds nothing.
bool CompileGlslToSpv(const std::string& glsl, bool fragment, std::vector<uint32_t>& spirv, std::string& error);

}  // namespace switch_vk
