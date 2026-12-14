#pragma once
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace pb::ai {
/// Hashed character 3-5 grams; must match ai/training/data.py.
std::vector<std::int64_t> features(const std::string& domain);

struct Options { bool use_gpu = false; int gpu_memory_mb = 256; int timeout_ms = 50; };
/// Lowercase hex SHA-256.
std::string sha256(const std::string& data);

/// ONNX Runtime classifier, CPU unless a CUDA build is asked for the GPU.
/// Construction throws if the model is missing or differs from the one this program was built with.
class Classifier {
public:
    explicit Classifier(const std::filesystem::path& model, const Options& options = {});
    bool on_gpu() const;
    ~Classifier();
    /// Probability (0..1) that a normalized domain is adult-related.
    float score(const std::string& domain);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
