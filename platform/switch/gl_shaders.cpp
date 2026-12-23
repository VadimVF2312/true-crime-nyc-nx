// HLSL (the PC renderers' shader source) to GLSL 4.30 for the Switch's OpenGL renderer: see gl_shaders.h.
#include "gl_shaders.h"

#include <glslang/Public/ResourceLimits.h>
#include <glslang/Public/ShaderLang.h>
#include <SPIRV/GlslangToSpv.h>
#include <spirv_glsl.hpp>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#include "core/log.h"

namespace gpu::gl {

namespace {

// vertex and draw constants, then textures t0..t3 and samplers s0..s3: the Vulkan renderer's InjectBindings layout,
// so the HLSL the shared generator writes compiles the same way it does for Vulkan
std::string InjectBindings(const std::string& src) {
    std::string out;
    out.reserve(src.size() + 512);
    size_t start = 0;
    while (start < src.size()) {
        size_t end = src.find('\n', start);
        if (end == std::string::npos) end = src.size();
        const std::string line = src.substr(start, end - start);
        const size_t text = line.find_first_not_of(" \t");
        const std::string trimmed = text == std::string::npos ? std::string() : line.substr(text);
        std::string prefix;
        if (trimmed.rfind("cbuffer VC", 0) == 0) {
            prefix = "[[vk::binding(0, 0)]] ";
        } else if (trimmed.rfind("cbuffer DC", 0) == 0) {
            prefix = "[[vk::binding(1, 0)]] ";
        } else if (trimmed.rfind("cbuffer VCP", 0) == 0) {
            prefix = "[[vk::binding(10, 0)]] ";
        } else if (size_t p = trimmed.find(" : register(t"); p != std::string::npos) {
            p += 13;
            if (p < trimmed.size() && trimmed[p] >= '0' && trimmed[p] <= '3')
                prefix = "[[vk::binding(" + std::to_string(2 + (trimmed[p] - '0')) + ", 0)]] ";
            else if (p < trimmed.size() && trimmed[p] == '4')
                prefix = "[[vk::binding(0, 1)]] ";
        } else if (size_t q = trimmed.find(" : register(s"); q != std::string::npos) {
            q += 13;
            if (q < trimmed.size() && trimmed[q] >= '0' && trimmed[q] <= '3')
                prefix = "[[vk::binding(" + std::to_string(6 + (trimmed[q] - '0')) + ", 0)]] ";
        }
        out += prefix;
        out += trimmed;
        if (end < src.size()) out += '\n';
        start = end + (end < src.size() ? 1 : 0);
    }
    return out;
}

void ReplaceOnce(std::string& s, const char* from, const char* to) {
    const size_t at = s.find(from);
    if (at != std::string::npos) s.replace(at, std::strlen(from), to);
}

bool IdentChar(char c) { return std::isalnum(uint8_t(c)) || c == '_'; }

bool OpaqueType(const std::string& param) {
    return param.rfind("Texture", 0) == 0 || param.rfind("Sampler", 0) == 0;
}

std::string Trim(const std::string& s) {
    const size_t a = s.find_first_not_of(" \t\n");
    if (a == std::string::npos) return {};
    return s.substr(a, s.find_last_not_of(" \t\n") - a + 1);
}

// comma-separated arguments at depth 0 of s[open + 1 .. the matching ')'), and where that ')' is
std::vector<std::string> SplitArgs(const std::string& s, size_t open, size_t& close) {
    std::vector<std::string> args;
    int depth = 0;
    size_t start = open + 1;
    for (size_t i = open + 1; i < s.size(); i++) {
        const char c = s[i];
        if (c == '(' || c == '[') depth++;
        else if ((c == ')' || c == ']') && depth > 0) depth--;
        else if (c == ')' && depth == 0) {
            const std::string last = Trim(s.substr(start, i - start));
            if (!last.empty() || !args.empty()) args.push_back(last);
            close = i;
            return args;
        } else if (c == ',' && depth == 0) {
            args.push_back(Trim(s.substr(start, i - start)));
            start = i + 1;
        }
    }
    close = std::string::npos;
    return {};
}

// every whole-identifier `from` in s replaced by `to`, outside member accesses (.from)
std::string ReplaceIdent(const std::string& s, const std::string& from, const std::string& to) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size();) {
        if (s.compare(i, from.size(), from) == 0 && (i == 0 || (!IdentChar(s[i - 1]) && s[i - 1] != '.')) &&
            (i + from.size() == s.size() || !IdentChar(s[i + from.size()]))) {
            out += to;
            i += from.size();
        } else {
            out += s[i++];
        }
    }
    return out;
}

// Textures and samplers passed as function arguments need spirv-opt's HLSL legalization (inlining) before they
// reach a binding; this build has no spirv-opt, so a function with texture or sampler parameters is copied once
// per distinct set of texture arguments it is called with, the copy naming the globals directly.
std::string SpecializeTextureFunctions(std::string s) {
    struct Fn {
        size_t begin, end;  // the definition, through its closing brace
        std::string ret, name, body;
        std::vector<std::string> types, names;
    };
    std::vector<Fn> fns;
    for (size_t at = 0; (at = s.find(") {\n", at)) != std::string::npos; at += 4) {
        const size_t line = s.rfind('\n', at);
        const size_t begin = line == std::string::npos ? 0 : line + 1;
        const size_t open = s.find('(', begin);
        if (open == std::string::npos || open > at) continue;
        const std::string head = s.substr(begin, open - begin);
        const size_t space = head.rfind(' ');
        if (space == std::string::npos || head.find_first_of(" \t") != space) continue;
        size_t close = 0;
        const std::vector<std::string> params = SplitArgs(s, open, close);
        if (close != at) continue;
        Fn f;
        bool opaque = false;
        for (const std::string& p : params) {
            const size_t sp = p.rfind(' ');
            if (sp == std::string::npos) break;
            f.types.push_back(Trim(p.substr(0, sp)));
            f.names.push_back(Trim(p.substr(sp + 1)));
            opaque = opaque || OpaqueType(f.types.back());
        }
        if (!opaque || f.types.size() != params.size()) continue;
        int depth = 0;
        size_t end = at + 2;
        for (; end < s.size(); end++) {
            if (s[end] == '{') depth++;
            else if (s[end] == '}' && --depth == 0) break;
        }
        if (end >= s.size()) continue;
        f.begin = begin;
        f.end = end + 1;
        f.ret = head.substr(0, space);
        f.name = head.substr(space + 1);
        f.body = s.substr(at + 2, end + 1 - (at + 2));
        fns.push_back(std::move(f));
    }
    // callers come after their callees: specialise the last definition first, so a texture parameter it passes on
    // is already a global by the time the callee's turn comes
    for (size_t k = fns.size(); k-- > 0;) {
        const Fn& f = fns[k];
        std::vector<std::string> keys;  // distinct opaque argument lists, as written into the copies' names
        std::vector<std::vector<std::string>> key_args;
        std::string out;
        size_t from = 0, first_call = std::string::npos;
        for (size_t at = f.end; (at = s.find(f.name + "(", at)) != std::string::npos;) {
            if (at > 0 && IdentChar(s[at - 1])) {
                at += f.name.size();
                continue;
            }
            size_t close = 0;
            const std::vector<std::string> args = SplitArgs(s, at + f.name.size(), close);
            if (close == std::string::npos || args.size() != f.types.size()) {
                at += f.name.size();
                continue;
            }
            std::string key;
            std::vector<std::string> opaque_args;
            std::string rest;
            for (size_t i = 0; i < args.size(); i++) {
                if (OpaqueType(f.types[i])) {
                    key += "_" + args[i];
                    opaque_args.push_back(args[i]);
                } else {
                    rest += (rest.empty() ? "" : ", ") + args[i];
                }
            }
            if (std::find(keys.begin(), keys.end(), key) == keys.end()) {
                keys.push_back(key);
                key_args.push_back(opaque_args);
            }
            if (first_call == std::string::npos) first_call = out.size() + (at - from);
            out += s.substr(from, at - from) + f.name + key + "(" + rest + ")";
            from = close + 1;
            at = close + 1;
        }
        out += s.substr(from);
        // the copies go just before the top-level definition of the first caller, after every global it names
        size_t place = out.size();
        if (first_call != std::string::npos) {
            int depth = 0;
            size_t line = 0;
            for (size_t i = 0; i < first_call; i++) {
                if (out[i] == '\n') line = i + 1;
                else if (out[i] == '{' && depth++ == 0) place = line;
                else if (out[i] == '}') depth--;
            }
            if (depth == 0) place = first_call;  // a call outside any function: cannot happen in the generator's HLSL
        }
        std::string copies;
        for (size_t c = 0; c < keys.size(); c++) {
            std::string params, body = f.body;
            for (size_t i = 0, o = 0; i < f.types.size(); i++) {
                if (OpaqueType(f.types[i])) {
                    body = ReplaceIdent(body, f.names[i], key_args[c][o++]);
                } else {
                    params += (params.empty() ? "" : ", ") + f.types[i] + " " + f.names[i];
                }
            }
            copies += f.ret + " " + f.name + keys[c] + "(" + params + ") " + body + "\n";
        }
        if (place < f.end) place = f.end;
        s = out.substr(0, f.begin) + out.substr(f.end, place - f.end) + copies + out.substr(place);
        // the definitions before this one have not moved
    }
    return s;
}

// the Vulkan renderer's VulkanShaderSource fixes: its define, the y-down clip space and the motion direction
std::string VulkanSource(const std::string& hlsl) {
    std::string s = "#define TCNYC_VULKAN 1\n" + SpecializeTextureFunctions(InjectBindings(hlsl));
    ReplaceOnce(s, "q.y = 1 - p.y * 2 / surf.y;", "q.y = p.y * 2 / surf.y - 1;");
    ReplaceOnce(s, "qp.y = 1 - pp.y * 2 / surf.y;", "qp.y = pp.y * 2 / surf.y - 1;");
    ReplaceOnce(s, "(was - now) * float2(0.5, -0.5)", "(was - now) * float2(0.5, 0.5)");
    return s;
}

std::once_flag g_init;
std::atomic<int> g_logged{0};
int g_log_limit = 6;

void LogFailure(const char* what, const std::string& message, const std::string& source) {
    if (g_logged.fetch_add(1) >= g_log_limit) return;
    LOGE("gl: %s: %s", what, message.c_str());
    // the first lines of the failing source, so the log shows which generator path wrote it
    size_t at = 0;
    for (int line = 0; line < 12 && at < source.size(); line++) {
        size_t end = source.find('\n', at);
        if (end == std::string::npos) end = source.size();
        LOGE("gl:   | %s", source.substr(at, end - at).c_str());
        at = end + 1;
    }
}

bool CompileSpirv(const std::string& source, Stage stage, const char* entry, std::vector<uint32_t>& spirv) {
    std::call_once(g_init, [] { glslang::InitializeProcess(); });
    const EShLanguage lang = stage == Stage::Vertex ? EShLangVertex : EShLangFragment;
    glslang::TShader shader(lang);
    const char* text = source.c_str();
    const int length = int(source.size());
    shader.setStringsWithLengths(&text, &length, 1);
    shader.setEntryPoint(entry);
    shader.setSourceEntryPoint(entry);
    // shaderc's HLSL setup, as the Vulkan renderer compiles it: Vulkan 1.1 rules, locations assigned in order
    shader.setEnvInput(glslang::EShSourceHlsl, lang, glslang::EShClientVulkan, 100);
    shader.setEnvClient(glslang::EShClientVulkan, glslang::EShTargetVulkan_1_1);
    shader.setEnvTarget(glslang::EShTargetSpv, glslang::EShTargetSpv_1_3);
    shader.setAutoMapLocations(true);
    const EShMessages messages =
        EShMessages(EShMsgSpvRules | EShMsgVulkanRules | EShMsgReadHlsl | EShMsgHlslLegalization);
    if (!shader.parse(GetDefaultResources(), 100, false, messages)) {
        LogFailure(stage == Stage::Vertex ? "vertex shader" : "pixel shader", shader.getInfoLog(), source);
        return false;
    }
    glslang::TProgram program;
    program.addShader(&shader);
    if (!program.link(messages) || !program.mapIO()) {
        LogFailure("shader link", program.getInfoLog(), source);
        return false;
    }
    glslang::SpvOptions options;
    options.generateDebugInfo = false;
    options.disableOptimizer = true;
    options.validate = false;
    spv::SpvBuildLogger logger;
    glslang::GlslangToSpv(*program.getIntermediate(lang), spirv, &logger, &options);
    if (spirv.empty()) {
        LogFailure("SPIR-V", logger.getAllMessages(), source);
        return false;
    }
    return true;
}

std::string CrossCompile(std::vector<uint32_t>&& spirv, Stage stage) {
    spirv_cross::CompilerGLSL glsl(std::move(spirv));
    spirv_cross::CompilerGLSL::Options options;
    options.version = 430;
    options.es = false;
    options.vulkan_semantics = false;
    options.separate_shader_objects = false;
    options.enable_420pack_extension = true;  // layout(binding = N) on blocks and samplers
    options.vertex.fixup_clipspace = stage == Stage::Vertex;  // Vulkan's 0..1 depth to GL's -1..1
    options.vertex.flip_vert_y = false;                         // kept y-down: see gl_shaders.h
    glsl.set_common_options(options);

    // texture t<i> with sampler s<i> becomes one GL sampler on unit i; a Load (texelFetch) of a texture never
    // sampled gets a dummy sampler so it still has one
    const spirv_cross::VariableID dummy = glsl.build_dummy_sampler_for_combined_images();
    glsl.build_combined_image_samplers();
    for (const auto& c : glsl.get_combined_image_samplers()) {
        // the HLSL names its textures tex0..tex3 (stages) and tex4 (the AO factor); the name survives where the
        // binding decoration may not
        const std::string name = glsl.get_name(c.image_id);
        uint32_t stage = 0;
        if (name.size() == 4 && name.compare(0, 3, "tex") == 0 && name[3] >= '0' && name[3] <= '4') {
            stage = uint32_t(name[3] - '0');
        } else {
            const uint32_t binding = glsl.get_decoration(c.image_id, spv::DecorationBinding);
            stage = binding >= 2 && binding <= 5 ? binding - 2 : 4;
        }
        // units: 0..3 the stages, 4..7 the same textures read without a sampler (Load, GetDimensions: Mesa refuses
        // one unit used as both a shadow and a plain sampler), 8 the AO factor
        const bool raw = dummy != 0 && c.sampler_id == dummy;
        const uint32_t unit = stage == 4 ? 8 : stage + (raw ? 4 : 0);
        glsl.set_name(c.combined_id, raw ? "tex" + std::to_string(stage) + "_raw" : "tex" + std::to_string(stage));
        glsl.set_decoration(c.combined_id, spv::DecorationBinding, unit);
        glsl.unset_decoration(c.combined_id, spv::DecorationDescriptorSet);
    }
    const spirv_cross::ShaderResources res = glsl.get_shader_resources();
    for (const auto& ub : res.uniform_buffers) {
        glsl.unset_decoration(ub.id, spv::DecorationDescriptorSet);
    }
    std::string out = glsl.compile();
    // the y-down convention reads gl_FragCoord bottom-up already (row 0 is the guest's top): no upper-left origin
    for (const char* drop : {"layout(origin_upper_left) in vec4 gl_FragCoord;\n"}) ReplaceOnce(out, drop, "");
    return out;
}

}  // namespace

void SetFailureLogLimit(int n) { g_log_limit = n; }

std::string HlslToGlsl(const std::string& hlsl, Stage stage, const char* entry) {
    const std::string source = VulkanSource(hlsl);
    std::vector<uint32_t> spirv;
    if (!CompileSpirv(source, stage, entry, spirv)) return {};
    try {
        return CrossCompile(std::move(spirv), stage);
    } catch (const std::exception& e) {
        LogFailure("SPIRV-Cross", e.what(), source);
        return {};
    }
}

}  // namespace gpu::gl
