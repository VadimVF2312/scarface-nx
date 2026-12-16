// glslang backend for vk_sh::ShaderCache on the Switch: the Android port compiles its generated GLSL with shaderc, which
// devkitPro does not package. glslang 15.4 is built for devkitA64 alongside this port (third_party/glslang) and
// produces the same SPIR-V 1.0 for Vulkan 1.1.
#include "switch_glslang.h"

#include <atomic>
#include <chrono>
#include <mutex>

#include <glslang/Public/ResourceLimits.h>
#include <glslang/Public/ShaderLang.h>
#include <SPIRV/GlslangToSpv.h>

#include "core/log.h"

namespace switch_vk {

namespace {

void InitOnce() {
    static std::once_flag once;
    std::call_once(once, [] {
        if (!glslang::InitializeProcess()) LOGE("glslang: InitializeProcess failed");
    });
}

std::string InfoLog(glslang::TShader& shader, glslang::TProgram& program) {
    std::string text;
    if (shader.getInfoLog()[0]) text += shader.getInfoLog();
    if (program.getInfoLog()[0]) {
        if (!text.empty()) text += '\n';
        text += program.getInfoLog();
    }
    return text;
}

}  // namespace

bool CompileGlslToSpv(const std::string& glsl, bool fragment, std::vector<uint32_t>& spirv, std::string& error) {
    InitOnce();
    spirv.clear();
    error.clear();

    static std::atomic<uint32_t> compiled{0};
    const uint32_t job = compiled.fetch_add(1, std::memory_order_relaxed) + 1;
    const auto started = std::chrono::steady_clock::now();
    if (job <= 64)
        LOGR("glslang: %s shader %u compile (%zu bytes)", fragment ? "frag" : "vert", job, glsl.size());

    const EShLanguage stage = fragment ? EShLangFragment : EShLangVertex;
    glslang::TShader shader(stage);
    const char* source = glsl.c_str();
    shader.setStrings(&source, 1);
    shader.setEntryPoint("main");
    shader.setEnvInput(glslang::EShSourceGlsl, stage, glslang::EShClientVulkan, 100);
    shader.setEnvClient(glslang::EShClientVulkan, glslang::EShTargetVulkan_1_1);
    shader.setEnvTarget(glslang::EShTargetSpv, glslang::EShTargetSpv_1_0);

    glslang::TProgram program;
    if (!shader.parse(GetDefaultResources(), 450, false, EShMsgDefault)) {
        error = InfoLog(shader, program);
        return false;
    }
    program.addShader(&shader);
    if (!program.link(EShMsgDefault)) {
        error = InfoLog(shader, program);
        return false;
    }

    glslang::SpvOptions options;
    options.disableOptimizer = false;
    options.optimizeSize = false;
    spv::SpvBuildLogger logger;
    glslang::GlslangToSpv(*program.getIntermediate(stage), spirv, &logger, &options);
    const std::string log = logger.getAllMessages();
    if (!log.empty()) LOGR("glslang: %s", log.c_str());
    if (spirv.empty()) {
        error = "glslang produced no SPIR-V";
        return false;
    }
    const long long ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count();
    if (job <= 64 || ms >= 250)
        LOGR("glslang: %s shader %u done in %lld ms (%zu words)", fragment ? "frag" : "vert", job, ms, spirv.size());
    return true;
}

}  // namespace switch_vk
