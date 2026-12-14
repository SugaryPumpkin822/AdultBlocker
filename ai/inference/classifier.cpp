#include "inference/classifier.hpp"
#include <onnxruntime_cxx_api.h>
#include <array>
#include <bit>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <fstream>
#include <mutex>
#include <set>
#include <thread>

namespace pb::ai {
std::vector<std::int64_t> features(const std::string& domain) {
    const std::string text = "^" + domain + "$";
    std::set<std::int64_t> found;
    for (std::size_t n = 3; n <= 5; ++n)
        for (std::size_t i = 0; i + n <= text.size(); ++i) {
            std::uint32_t hash = 2166136261u;  // FNV-1a
            for (std::size_t j = i; j < i + n; ++j) hash = (hash ^ static_cast<unsigned char>(text[j])) * 16777619u;
            found.insert(hash % (1u << 20));
        }
    return {found.begin(), found.end()};
}

std::string sha256(const std::string& input) {
    static constexpr std::array<std::uint32_t, 64> k{
        0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
        0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
        0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
        0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2};
    std::array<std::uint32_t, 8> h{0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19};
    std::string data = input + '\x80';
    while (data.size() % 64 != 56) data += '\0';
    for (int shift = 56; shift >= 0; shift -= 8) data += static_cast<char>((static_cast<std::uint64_t>(input.size()) * 8) >> shift);
    for (std::size_t block = 0; block < data.size(); block += 64) {
        std::array<std::uint32_t, 64> w{};
        for (std::size_t i = 0; i < 16; ++i)
            for (std::size_t j = 0; j < 4; ++j) w[i] = (w[i] << 8) | static_cast<unsigned char>(data[block + i * 4 + j]);
        for (std::size_t i = 16; i < 64; ++i)
            w[i] = w[i - 16] + w[i - 7] + (std::rotr(w[i - 15], 7) ^ std::rotr(w[i - 15], 18) ^ (w[i - 15] >> 3)) +
                   (std::rotr(w[i - 2], 17) ^ std::rotr(w[i - 2], 19) ^ (w[i - 2] >> 10));
        auto v = h;
        for (std::size_t i = 0; i < 64; ++i) {
            const auto t1 = v[7] + (std::rotr(v[4], 6) ^ std::rotr(v[4], 11) ^ std::rotr(v[4], 25)) + ((v[4] & v[5]) ^ (~v[4] & v[6])) + k[i] + w[i];
            const auto t2 = (std::rotr(v[0], 2) ^ std::rotr(v[0], 13) ^ std::rotr(v[0], 22)) + ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
            v = {t1 + t2, v[0], v[1], v[2], v[3] + t1, v[4], v[5], v[6]};
        }
        for (std::size_t i = 0; i < 8; ++i) h[i] += v[i];
    }
    std::string hex;
    for (const auto word : h) { char part[9]; std::snprintf(part, sizeof part, "%08x", static_cast<unsigned>(word)); hex += part; }
    return hex;
}

/// One watchdog thread terminates a run that exceeds its deadline.
struct Classifier::Impl {
    Ort::Env env{ORT_LOGGING_LEVEL_WARNING, "pornblock"};
    Ort::Session session{nullptr};
    bool gpu = false;
    std::chrono::milliseconds timeout{50};
    std::mutex run_mutex, mutex;
    std::condition_variable_any wake;
    Ort::RunOptions* active = nullptr;
    std::uint64_t generation = 0;
    std::jthread watchdog{[this](std::stop_token stop) {
        std::unique_lock lock(mutex);
        while (wake.wait(lock, stop, [this] { return active != nullptr; })) {
            const auto mine = generation;
            if (!wake.wait_for(lock, stop, timeout, [&] { return active == nullptr || generation != mine; }) && active) {
                active->SetTerminate();
                active = nullptr;
            }
        }
    }};
};

Classifier::Classifier(const std::filesystem::path& model, const Options& settings) : impl_(std::make_unique<Impl>()) {
    std::ifstream in(model, std::ios::binary);
    if (!in) throw std::runtime_error("classifier model not found");
    const std::string bytes{std::istreambuf_iterator<char>(in), {}};
    if (sha256(bytes) != PB_MODEL_SHA256) throw std::runtime_error("classifier model does not match this version");
    impl_->timeout = std::chrono::milliseconds(settings.timeout_ms);
    const auto make = [&](bool gpu) {
        Ort::SessionOptions options;
        options.SetIntraOpNumThreads(1);
        if (gpu) {
            OrtCUDAProviderOptions cuda{};
            cuda.gpu_mem_limit = static_cast<std::size_t>(settings.gpu_memory_mb) * 1024 * 1024;
            options.AppendExecutionProvider_CUDA(cuda);
        }
        return Ort::Session(impl_->env, bytes.data(), bytes.size(), options);
    };
#ifdef PB_CUDA
    if (settings.use_gpu) {
        try {
            impl_->session = make(true);
            impl_->gpu = true;
            return;
        } catch (const Ort::Exception&) {  // reported through on_gpu(); fall back to CPU
        }
    }
#endif
    impl_->session = make(false);
}

Classifier::~Classifier() = default;
bool Classifier::on_gpu() const { return impl_->gpu; }

float Classifier::score(const std::string& domain) {
    if (domain.empty() || domain.size() > 253) throw std::invalid_argument("invalid domain length");
    auto ids = features(domain);
    const std::int64_t shape = static_cast<std::int64_t>(ids.size());
    const auto memory = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
    const auto input = Ort::Value::CreateTensor<std::int64_t>(memory, ids.data(), ids.size(), &shape, 1);
    const char* in = "indices";
    const char* out = "probability";
    const std::lock_guard one(impl_->run_mutex);
    Ort::RunOptions run;
    { std::lock_guard lock(impl_->mutex); impl_->active = &run; ++impl_->generation; }
    impl_->wake.notify_all();
    const auto done = [&] {
        { std::lock_guard lock(impl_->mutex); impl_->active = nullptr; }
        impl_->wake.notify_all();
    };
    try {
        auto result = impl_->session.Run(run, &in, &input, 1, &out, 1);
        done();
        return result[0].GetTensorData<float>()[0];
    } catch (...) {
        done();
        throw;
    }
}
}
