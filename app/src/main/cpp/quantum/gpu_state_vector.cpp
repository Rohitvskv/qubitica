#include "engine_compute.h"
#include "gpu_state_vector.h"
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl31.h>
#include <cmath>
#include <cstring>
#include <memory>

#include <GLES2/gl2ext.h>

namespace qubitica {
namespace {
struct Context {
    EGLDisplay display = EGL_NO_DISPLAY;
    EGLContext context = EGL_NO_CONTEXT;
    EGLSurface surface = EGL_NO_SURFACE;
    bool active = false;
    bool initialized = false;
    bool unbind() {
        if (active && !eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT)) return false;
        active = false;
        return true;
    }
    ~Context() {
        if (active) {
            // Failed or cancelled work can still have commands queued.
            glFinish();
            unbind();
        }
        if (surface != EGL_NO_SURFACE) eglDestroySurface(display, surface);
        if (context != EGL_NO_CONTEXT) eglDestroyContext(display, context);
        if (initialized) eglTerminate(display);
    }
    bool start() {
        if (eglGetCurrentContext() != EGL_NO_CONTEXT || eglQueryAPI() != EGL_OPENGL_ES_API)
            return false;
        if (context != EGL_NO_CONTEXT && surface != EGL_NO_SURFACE) {
            active = eglMakeCurrent(display, surface, surface, context);
            return active;
        }
        display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
        if (display == EGL_NO_DISPLAY || !eglInitialize(display, nullptr, nullptr)) return false;
        initialized = true;
        const EGLint configAttributes[]{EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE,
            EGL_OPENGL_ES3_BIT_KHR, EGL_NONE};
        EGLConfig config;
        EGLint count = 0;
        if (!eglChooseConfig(display, configAttributes, &config, 1, &count) || count == 0) return false;
        const EGLint contextAttributes[]{EGL_CONTEXT_MAJOR_VERSION_KHR, 3, EGL_CONTEXT_MINOR_VERSION_KHR, 1, EGL_NONE};
        const EGLint surfaceAttributes[]{EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE};
        context = eglCreateContext(display, config, EGL_NO_CONTEXT, contextAttributes);
        surface = eglCreatePbufferSurface(display, config, surfaceAttributes);
        if (context == EGL_NO_CONTEXT || surface == EGL_NO_SURFACE) return false;
        active = eglMakeCurrent(display, surface, surface, context);
        return active;
    }
};

} // namespace

struct GpuSession {
    Context context;
    // EGL context destruction releases its private GL objects.
    GLuint program = 0, buffer = 0;
    GLsizeiptr bufferBytes = 0;
};

namespace {
template<typename SessionPointer>
struct ReuseLease {
    SessionPointer* cached;
    bool success = false;
    ~ReuseLease() {
        if (!cached) return;
        if (!success || !(*cached)->context.unbind()) cached->reset();
    }
};

struct GpuTimer {
    GLuint query = 0;
    PFNGLGETQUERYOBJECTUI64VEXTPROC getTime = nullptr;
    PFNGLENDQUERYEXTPROC end = nullptr;
    PFNGLDELETEQUERIESEXTPROC remove = nullptr;
    ~GpuTimer() { if (query) remove(1, &query); }
    void start() {
        GLint count = 0;
        glGetIntegerv(GL_NUM_EXTENSIONS, &count);
        bool supported = false;
        for (GLint i = 0; i < count; ++i) {
            const auto* ext = reinterpret_cast<const char*>(glGetStringi(GL_EXTENSIONS, i));
            if (ext && std::strcmp(ext, "GL_EXT_disjoint_timer_query") == 0) {
                supported = true;
                break;
            }
        }
        if (!supported) return;
        const auto gen = reinterpret_cast<PFNGLGENQUERIESEXTPROC>(eglGetProcAddress("glGenQueriesEXT"));
        const auto begin = reinterpret_cast<PFNGLBEGINQUERYEXTPROC>(eglGetProcAddress("glBeginQueryEXT"));
        end = reinterpret_cast<PFNGLENDQUERYEXTPROC>(eglGetProcAddress("glEndQueryEXT"));
        remove = reinterpret_cast<PFNGLDELETEQUERIESEXTPROC>(eglGetProcAddress("glDeleteQueriesEXT"));
        getTime = reinterpret_cast<PFNGLGETQUERYOBJECTUI64VEXTPROC>(eglGetProcAddress("glGetQueryObjectui64vEXT"));
        if (!gen || !begin || !end || !remove || !getTime) return;
        gen(1, &query);
        if (!query) return;
        begin(GL_TIME_ELAPSED_EXT, query);
        if (glGetError() != GL_NO_ERROR) {
            remove(1, &query);
            query = 0;
        }
    }
    void finish() { if (query) end(GL_TIME_ELAPSED_EXT); }
    void collect(ShotProfile& profile) {
        if (!query) return;
        GLuint64 elapsed = 0;
        getTime(query, GL_QUERY_RESULT_EXT, &elapsed);
        GLint disjoint = 0;
        glGetIntegerv(GL_GPU_DISJOINT_EXT, &disjoint);
        if (!disjoint && elapsed > 0 && glGetError() == GL_NO_ERROR) {
            profile.gpuTimeNs = elapsed;
            profile.gpuTimerValid = true;
        }
    }
};

bool finishBatch(const ShotOptions& options) {
    const auto fence = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
    if (!fence) return false;
    auto status = glClientWaitSync(fence, GL_SYNC_FLUSH_COMMANDS_BIT, 100000000);
    for (int attempt = 1; attempt < 50 && status == GL_TIMEOUT_EXPIRED &&
           !(options.cancellation && options.cancellation->load(std::memory_order_relaxed)); ++attempt) {
        status = glClientWaitSync(fence, 0, 100000000);
    }
    glDeleteSync(fence);
    options.checkCancellation();
    return status == GL_ALREADY_SIGNALED || status == GL_CONDITION_SATISFIED;
}

struct MappedState {
    const float* data;

    explicit MappedState(GLsizeiptr bytes)
        : data(static_cast<const float*>(glMapBufferRange(GL_SHADER_STORAGE_BUFFER, 0, bytes, GL_MAP_READ_BIT))) {}
    ~MappedState() { if (data) glUnmapBuffer(GL_SHADER_STORAGE_BUFFER); }
    bool close() {
        data = nullptr;
        return glUnmapBuffer(GL_SHADER_STORAGE_BUFFER) == GL_TRUE;
    }
};

struct Operation { GLuint kind, target, second, controls; };
constexpr const char* source = R"glsl(#version 310 es
precision highp float;
precision highp int;
layout(local_size_x=128) in;
layout(std430, binding=0) buffer State { highp vec2 values[]; };
uniform highp uvec4 gate;
void main() {
    uint lower = gate.y - 1u;
    uint i = gl_GlobalInvocationID.x;
    uint base = (i & lower) | ((i & ~lower) << 1u);
    uint upper = base | gate.y;
    if ((base & gate.w) != gate.w || (gate.x == 6u && (base & gate.z) != 0u)) return;
    vec2 a = values[base];
    vec2 b = values[upper];
    if (gate.x == 1u) {
        values[base] = b;
        values[upper] = a;
    } else if (gate.x == 2u) {
        values[base] = (a + b) * 0.7071067811865475;
        values[upper] = (a - b) * 0.7071067811865475;
    } else if (gate.x == 3u) {
        values[upper] = -b;
    } else if (gate.x == 4u) {
        values[upper] = vec2(-b.y,b.x);
    } else if (gate.x == 5u) {
        values[upper] = vec2(b.x-b.y,b.x+b.y) * 0.7071067811865475;
    } else if (gate.x == 6u) {
        uint other = base | gate.z;
        values[upper] = values[other];
        values[other] = b;
    }
}
)glsl";

std::optional<Operation> translate(const GateOperation& gate) {
    GLuint kind;
    switch (gate.gate) {
        case Gate::X: case Gate::CX: kind = 1; break;
        case Gate::H: kind = 2; break;
        case Gate::Z: case Gate::CZ: kind = 3; break;
        case Gate::S: kind = 4; break;
        case Gate::T: kind = 5; break;
        case Gate::Swap: kind = 6; break;
        default: return std::nullopt;
    }
    GLuint controls = 0;
    for (const auto wire : gate.controls) controls |= 1u << wire;
    return Operation{kind, 1u << gate.targets.front(),
        gate.targets.size() == 2 ? 1u << gate.targets[1] : 0u, controls};
}
} // namespace

static bool executeGpu(const Circuit& circuit, std::size_t prefix, const ShotOptions& options,
                       std::optional<std::size_t> diagnosticBatch, const MappedGpuConsumer& consume,
                       std::vector<StateVector::Amplitude>* captured = nullptr) {
    // runShots has already validated the circuit and selected an ideal terminal prefix.
    if (circuit.qubits < 14 || circuit.qubits > 20 || prefix < 32) return false;
    auto* profile = options.profile;
    ProfileClock clock(profile != nullptr);
    std::vector<Operation> operations;
    for (std::size_t i = 0; i < prefix; ++i) {
        options.checkCancellation();
        const auto& gate = std::get<GateOperation>(circuit.instructions[i].operation);
        if (gate.gate == Gate::I) continue;
        const auto op = translate(gate);
        if (!op) return false;
        operations.push_back(*op);
    }
    if (profile) clock.mark(profile->translation);
#ifdef QUBITICA_GPU_TEST_FAULTS
    if (options.gpuTestFault == GpuTestFault::Context) return false;
#endif
    GpuSession local;
    auto* session = &local;
    std::unique_ptr<GpuSession>* reused = nullptr;
#ifdef QUBITICA_GPU_TEST_FAULTS
    if (options.gpuReuseResources) {
        if (eglGetCurrentContext() != EGL_NO_CONTEXT) return false;
        static thread_local std::unique_ptr<GpuSession> cached;
        if (!cached) cached = std::make_unique<GpuSession>();
        reused = &cached;
        session = cached.get();
    }
#endif
    ReuseLease<std::unique_ptr<GpuSession>> lease{reused};
    if (!session->context.start()) {
        if (options.gpuFailureReason) *options.gpuFailureReason = "OpenGL ES 3.1 compute context is unavailable.";
        return false;
    }
    GLint minor = 0, major = 0, groups = 0, maxBytes = 0;
    glGetIntegerv(GL_MAJOR_VERSION, &major);
    glGetIntegerv(GL_MINOR_VERSION, &minor);
    if (major < 3 || (major == 3 && minor < 1)) return false;
    glGetIntegeri_v(GL_MAX_COMPUTE_WORK_GROUP_COUNT, 0, &groups);
    glGetIntegerv(GL_MAX_SHADER_STORAGE_BLOCK_SIZE, &maxBytes);
    const auto count = std::size_t{1} << circuit.qubits;
    unsigned localSize = 128;
#ifdef QUBITICA_GPU_TEST_FAULTS
    localSize = options.gpuWorkgroupSize;
    if (localSize != 64 && localSize != 128 && localSize != 256) return false;
    if (reused && localSize != 128) return false;
    if (localSize != 128) {
        GLint maxLocalSize = 0, maxInvocations = 0;
        glGetIntegeri_v(GL_MAX_COMPUTE_WORK_GROUP_SIZE, 0, &maxLocalSize);
        glGetIntegerv(GL_MAX_COMPUTE_WORK_GROUP_INVOCATIONS, &maxInvocations);
        if (localSize > static_cast<unsigned>(std::min(maxLocalSize, maxInvocations))) return false;
    }
#endif
    const auto workgroups = static_cast<GLuint>(count / (2 * localSize));
    const auto bytes = count * 2 * sizeof(float);
    if (groups < static_cast<GLint>(workgroups) || maxBytes < static_cast<GLint>(bytes)) return false;
    if (profile) {
        clock.mark(profile->context);
        profile->ssboLimitBytes = maxBytes;
        profile->gpuBufferBytes = bytes;
    }
    auto& gl = *session;
    if (!gl.program) {
        const auto shader = glCreateShader(GL_COMPUTE_SHADER);
        if (!shader) return false;
        const char* shaderSource = source;
#ifdef QUBITICA_GPU_TEST_FAULTS
        std::string customSource;
        if (localSize != 128) {
            customSource = source;
            const std::string declaration = "local_size_x=128";
            customSource.replace(customSource.find(declaration), declaration.size(),
                                 "local_size_x=" + std::to_string(localSize));
            shaderSource = customSource.c_str();
        }
        if (options.gpuTestFault == GpuTestFault::Shader) shaderSource = "invalid compute shader";
#endif
        glShaderSource(shader, 1, &shaderSource, nullptr);
        glCompileShader(shader);
        GLint status = 0;
        glGetShaderiv(shader, GL_COMPILE_STATUS, &status);
        if (!status || !(gl.program = glCreateProgram())) {
            glDeleteShader(shader);
            return false;
        }
        glAttachShader(gl.program, shader);
        glLinkProgram(gl.program);
        glDeleteShader(shader);
        glGetProgramiv(gl.program, GL_LINK_STATUS, &status);
        if (!status) return false;
    }
    glUseProgram(gl.program);
    const GLint uniform = glGetUniformLocation(gl.program, "gate");
    if (uniform < 0) return false;
    if (profile) clock.mark(profile->shader);
    std::vector<float> initial(count * 2);
    initial[0] = 1;
    if (!gl.buffer) glGenBuffers(1, &gl.buffer);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, gl.buffer);
    if (profile) clock.mark(profile->bufferSetup);
    GLsizeiptr uploadBytes = bytes;
#ifdef QUBITICA_GPU_TEST_FAULTS
    if (options.gpuTestFault == GpuTestFault::Buffer) uploadBytes = -1;
#endif
    if (reused && uploadBytes == gl.bufferBytes) {
        glBufferSubData(GL_SHADER_STORAGE_BUFFER, 0, uploadBytes, initial.data());
    } else {
        glBufferData(GL_SHADER_STORAGE_BUFFER, uploadBytes, initial.data(), GL_DYNAMIC_COPY);
        gl.bufferBytes = uploadBytes;
    }
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, gl.buffer);
    if (glGetError() != GL_NO_ERROR) return false;
    if (profile) clock.mark(profile->allocationUpload);
    GpuTimer timer;
    if (profile) timer.start();
    // Long uninterrupted compute streams produced incorrect states on an Adreno device.
    // Keep short circuits on the existing asynchronous path and fence long streams in blocks.
    constexpr std::size_t longStreamThreshold = 512;
    constexpr std::size_t safeDispatchBatch = 128;
    const auto batch = diagnosticBatch.value_or(operations.size() > longStreamThreshold ? safeDispatchBatch : 0);
    std::size_t submitted = 0;
    for (const auto& op : operations) {
        options.checkCancellation();
        glUniform4ui(uniform, op.kind, op.target, op.second, op.controls);
        glDispatchCompute(workgroups, 1, 1);
        glMemoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT);
        if (batch && ++submitted % batch == 0 && submitted < operations.size()) {
            ProfileClock fenceClock(profile != nullptr);
            const bool completed = finishBatch(options);
            if (profile) {
                std::uint64_t wait = 0;
                fenceClock.mark(wait);
                profile->fenceWaitNs += wait;
            }
#ifdef QUBITICA_GPU_TEST_FAULTS
            if (options.gpuTestFault == GpuTestFault::Fence) return false;
#endif
            if (!completed) return false;
        }
    }
    glMemoryBarrier(GL_BUFFER_UPDATE_BARRIER_BIT);
    if (glGetError() != GL_NO_ERROR) return false;
    timer.finish();
    if (profile) clock.mark(profile->dispatch);
#ifdef QUBITICA_GPU_TEST_FAULTS
    if (options.gpuSeparateMapWait) {
        if (!finishBatch(options)) return false;
        if (profile) clock.mark(profile->preMapFenceNs);
    }
    if (options.gpuTestFault == GpuTestFault::ContextLost) {
        if (options.gpuFailureReason) *options.gpuFailureReason = "Injected OpenGL ES context loss.";
        return false;
    }
    if (options.gpuTestFault == GpuTestFault::Map) return false;
#endif
    MappedState mapped(bytes);
    if (!mapped.data) return false;
    options.checkCancellation();
#ifdef QUBITICA_GPU_TEST_FAULTS
    if (options.gpuTestFault == GpuTestFault::CancelReadback) throw SimulationCancelled{};
#endif
    if (profile) clock.mark(profile->mapWait);

    double norm = 0;
    if (captured) captured->resize(count);
    for (std::size_t i = 0; i < count; ++i) {
        if ((i & 16383) == 0) options.checkCancellation();
        const StateVector::Amplitude value{mapped.data[2 * i], mapped.data[2 * i + 1]};
        if (captured) (*captured)[i] = value;
        norm += std::norm(value);
    }
#ifdef QUBITICA_GPU_TEST_FAULTS
    if (options.gpuTestFault == GpuTestFault::InvalidNorm) norm = std::numeric_limits<double>::quiet_NaN();
#endif
    if (profile) profile->rawGpuNorm = norm;
    if (!(std::abs(norm - 1) < 1e-3)) return false;
    if (profile) clock.mark(profile->readback);
    const double scale = 1 / std::sqrt(norm);
    if (!captured) consume(mapped.data, count, scale);
    if (!mapped.close()) return false;
    if (captured) {
        for (std::size_t i = 0; i < count; ++i) {
            if ((i & 16383) == 0) options.checkCancellation();
            (*captured)[i] *= scale;
        }
    }
    options.checkCancellation();
    if (profile) {
        clock.mark(profile->normalize);
        timer.collect(*profile);
    }
    lease.success = true;
    return true;
}

std::optional<StateVector> tryGpuStateVector(const Circuit& circuit, std::size_t prefix,
                                             const ShotOptions& options,
                                             std::optional<std::size_t> diagnosticBatch) {
    std::vector<StateVector::Amplitude> amplitudes;
    if (!executeGpu(circuit, prefix, options, diagnosticBatch, {}, &amplitudes)) return std::nullopt;
    return StateVector::fromAmplitudes(circuit.qubits, std::move(amplitudes));
}

bool visitMappedGpuState(const Circuit& circuit, std::size_t prefix, const ShotOptions& options,
                         const MappedGpuConsumer& consume) {
    return executeGpu(circuit, prefix, options, std::nullopt, consume);
}
bool dispatchGlesEngine(std::vector<std::uint32_t>& words, const std::vector<EngineDispatch>& commands,
                        const ShotOptions& options, std::shared_ptr<GpuSession>& cached) {
    static constexpr const char* shaderSource =
#include "gles_engine_source.inc"
    ;
    if (eglGetCurrentContext() != EGL_NO_CONTEXT) return false;
    options.checkCancellation();
    // Keep resources across gates in this run. Destroy them on the caller
    // thread while EGL is still available.
    auto* profile = options.profile;
    ProfileClock profileClock(profile != nullptr);
    if (!cached) cached = std::make_shared<GpuSession>();
    ReuseLease<std::shared_ptr<GpuSession>> lease{&cached};
    auto& gpu = *cached;
    if (!gpu.context.start()) {
        if (options.gpuFailureReason) *options.gpuFailureReason = "OpenGL ES 3.1 compute context is unavailable.";
        return false;
    }
    GLint major = 0, minor = 0, maxBytes = 0, maxGroups = 0;
    glGetIntegerv(GL_MAJOR_VERSION, &major);
    glGetIntegerv(GL_MINOR_VERSION, &minor);
    if (major < 3 || (major == 3 && minor < 1)) return false;
    glGetIntegerv(GL_MAX_SHADER_STORAGE_BLOCK_SIZE, &maxBytes);
    glGetIntegeri_v(GL_MAX_COMPUTE_WORK_GROUP_COUNT, 0, &maxGroups);
    const auto bytes = words.size() * sizeof(words[0]);
    if (maxBytes <= 0 || bytes > static_cast<std::size_t>(maxBytes) || maxGroups <= 0) return false;
    if (!gpu.program) {
        const auto shader = glCreateShader(GL_COMPUTE_SHADER);
        if (!shader) return false;
        glShaderSource(shader, 1, &shaderSource, nullptr);
        glCompileShader(shader);
        GLint ok = GL_FALSE;
        glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
        if (!ok) { glDeleteShader(shader); return false; }
        gpu.program = glCreateProgram();
        if (!gpu.program) { glDeleteShader(shader); return false; }
        glAttachShader(gpu.program, shader);
        glLinkProgram(gpu.program);
        glDeleteShader(shader);
        glGetProgramiv(gpu.program, GL_LINK_STATUS, &ok);
        if (!ok) return false;
        glGenBuffers(1, &gpu.buffer);
    }
    glUseProgram(gpu.program);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, gpu.buffer);
    if (gpu.bufferBytes < static_cast<GLsizeiptr>(bytes)) {
        glBufferData(GL_SHADER_STORAGE_BUFFER, bytes, nullptr, GL_DYNAMIC_COPY);
        gpu.bufferBytes = bytes;
    }
    if (profile) profileClock.add(profile->sharedGpuSetup);
    glBufferSubData(GL_SHADER_STORAGE_BUFFER, 0, bytes, words.data());
    if (profile) profileClock.add(profile->sharedGpuUpload);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, gpu.buffer);
    const auto parameters = glGetUniformLocation(gpu.program, "parameters");
    const auto bounds = glGetUniformLocation(gpu.program, "bounds");
    if (parameters < 0 || bounds < 0 || glGetError() != GL_NO_ERROR) return false;
    for (const auto& command : commands) {
        options.checkCancellation();
        const auto groups = (command[4] + 127u) / 128u;
        if (!groups || groups > static_cast<unsigned>(maxGroups)) return false;
        glUniform4ui(parameters, command[0], command[1], command[2], command[3]);
        glUniform2ui(bounds, command[4], command[5]);
        glDispatchCompute(groups, 1, 1);
        glMemoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT);
    }
    glMemoryBarrier(GL_BUFFER_UPDATE_BARRIER_BIT);
    if (profile) profileClock.add(profile->sharedGpuDispatch);
    if (glGetError() != GL_NO_ERROR || !finishBatch(options)) return false;
    if (profile) profileClock.add(profile->sharedGpuFence);
#ifdef QUBITICA_GPU_TEST_FAULTS
    if (options.gpuTestFault == GpuTestFault::ContextLost) {
        if (options.gpuFailureReason) *options.gpuFailureReason = "Injected OpenGL ES context loss.";
        return false;
    }
#endif
    MappedState mapped(bytes);
    if (!mapped.data) return false;
    std::memcpy(words.data(), mapped.data, bytes);
    if (!mapped.close()) return false;
    if (profile) {
        profileClock.add(profile->sharedGpuReadback);
        ++profile->sharedGpuBatches;
        profile->computeDispatches += commands.size();
        profile->gpuBufferBytes = gpu.bufferBytes;
    }
    options.checkCancellation();
    lease.success = true;
    return true;
}

} // namespace qubitica