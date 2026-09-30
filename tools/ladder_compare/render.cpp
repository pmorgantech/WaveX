// Offline audition/measurement tool; never linked into a device image.
#include "implicit_ladder.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <string>
#include <vector>

namespace {
using WaveX::AudioEngine::ZdfLadder;
using WaveX::FilterExperiment::ImplicitLadder;
constexpr int kRate = 48000;
constexpr int kFrames = 3 * kRate;
constexpr double kPi = 3.14159265358979323846;

struct Case {
    const char* name;
    float cutoff, resonance, drive, level;
    ZdfLadder::Mode mode;
    bool seed = false, sweep = false;
};

void WriteLe(std::ostream& stream, uint32_t value, int bytes) {
    for (int i = 0; i < bytes; ++i)
        stream.put(static_cast<char>((value >> (8 * i)) & 0xff));
}

bool WriteWav(const std::filesystem::path& path, const std::vector<float>& samples, double gain) {
    std::ofstream stream(path, std::ios::binary);
    const auto bytes = static_cast<uint32_t>(samples.size() * 2);
    stream.write("RIFF", 4);
    WriteLe(stream, 36 + bytes, 4);
    stream.write("WAVEfmt ", 8);
    WriteLe(stream, 16, 4);
    WriteLe(stream, 1, 2);
    WriteLe(stream, 1, 2);
    WriteLe(stream, kRate, 4);
    WriteLe(stream, kRate * 2, 4);
    WriteLe(stream, 2, 2);
    WriteLe(stream, 16, 2);
    stream.write("data", 4);
    WriteLe(stream, bytes, 4);
    for (float sample: samples) {
        const double limited = std::clamp(static_cast<double>(sample) * gain, -1.0, 1.0);
        const auto pcm = static_cast<int16_t>(std::lround(limited * 32767.0));
        WriteLe(stream, static_cast<uint16_t>(pcm), 2);
    }
    return stream.good();
}

double Rms(const std::vector<float>& samples, size_t start = 0) {
    double sum = 0.0;
    for (size_t i = start; i < samples.size(); ++i)
        sum += static_cast<double>(samples[i]) * samples[i];
    return std::sqrt(sum / static_cast<double>(samples.size() - start));
}

float Peak(const std::vector<float>& samples) {
    float peak = 0.0f;
    for (float sample: samples)
        peak = std::max(peak, std::abs(sample));
    return peak;
}
}  // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "Usage: ladder_compare OUTPUT_DIRECTORY\n";
        return 1;
    }
    std::error_code error;
    const std::filesystem::path directory(argv[1]);
    std::filesystem::create_directories(directory, error);
    if (error) {
        std::cerr << error.message() << '\n';
        return 1;
    }
    const std::array<Case, 7> cases = {{
        {"clean_lp24", 1000, 0.5f, 1, 0.03f, ZdfLadder::Mode::LP24},
        {"driven_lp24", 1000, 0.9f, 4, 0.8f, ZdfLadder::Mode::LP24},
        {"high_lp24", 18000, 1.35f, 4, 0.8f, ZdfLadder::Mode::LP24},
        {"high_hp24", 18000, 1.35f, 4, 0.8f, ZdfLadder::Mode::HP24},
        {"high_bp24", 18000, 1.35f, 4, 0.8f, ZdfLadder::Mode::BP24},
        {"seeded_lp24", 1000, 1.35f, 1, 0.1f, ZdfLadder::Mode::LP24, true},
        {"sweep_lp24", 80, 0.7f, 2, 0.35f, ZdfLadder::Mode::LP24, false, true},
    }};
    constexpr const char* names[] = {"existing", "implicit", "implicit_bass_loss"};
    std::ofstream csv(directory / "measurements.csv");
    csv << "case,model,rms,peak,tail_rms,difference_db,max_loop_residual,raw_gain,matched_gain\n";
    csv << std::setprecision(10);
    for (const Case& test: cases) {
        ZdfLadder existing;
        std::array<ImplicitLadder, 2> candidate;
        existing.Init(kRate);
        for (auto& filter: candidate)
            filter.Init(kRate);
        candidate[1].SetPassbandCompensation(0.0f);
        existing.SetFreq(test.cutoff);
        existing.SetRes(test.resonance);
        existing.SetInputDrive(test.drive);
        existing.SetFilterMode(test.mode);
        for (auto& filter: candidate) {
            filter.SetFreq(test.cutoff);
            filter.SetRes(test.resonance);
            filter.SetInputDrive(test.drive);
            filter.SetFilterMode(test.mode);
        }
        std::array<std::vector<float>, 3> output;
        for (auto& samples: output)
            samples.resize(kFrames);
        std::array<double, 3> residual = {};
        for (int frame = 0; frame < kFrames; ++frame) {
            if (test.sweep && frame % 48 == 0) {
                const float hz = 80.0f * std::pow(225.0f, static_cast<float>(frame) / kFrames);
                existing.SetFreq(hz);
                for (auto& filter: candidate)
                    filter.SetFreq(hz);
            }
            // Deterministic harmonic source, then one second of zero input;
            // seeded case is a single impulse followed by zero throughout.
            const double time = static_cast<double>(frame) / kRate;
            const float signal =
                test.seed ? (frame == 0 ? test.level : 0.0f)
                : frame >= 2 * kRate
                    ? 0.0f
                    : test.level * static_cast<float>((std::sin(2 * kPi * 110 * time) +
                                                       0.5 * std::sin(2 * kPi * 997 * time) +
                                                       0.25 * std::sin(2 * kPi * 7001 * time)) /
                                                      1.75);
            output[0][static_cast<size_t>(frame)] = existing.Process(signal);
            for (size_t j = 0; j < candidate.size(); ++j) {
                output[j + 1][static_cast<size_t>(frame)] = candidate[j].Process(signal);
                residual[j + 1] = std::max(residual[j + 1], std::abs(candidate[j].LastResidual()));
            }
        }
        std::array<double, 3> rms, peak, matched_gain;
        double common_peak = 0.0, matched_peak = 0.0;
        for (size_t j = 0; j < output.size(); ++j) {
            rms[j] = Rms(output[j]);
            peak[j] = Peak(output[j]);
            matched_gain[j] = rms[j] > 0.0 ? 0.1 / rms[j] : 1.0;
            common_peak = std::max(common_peak, peak[j]);
            matched_peak = std::max(matched_peak, peak[j] * matched_gain[j]);
        }
        const double raw_gain = common_peak > 0.9 ? 0.9 / common_peak : 1.0;
        const double matched_safety = matched_peak > 0.9 ? 0.9 / matched_peak : 1.0;
        for (size_t j = 0; j < output.size(); ++j) {
            double delta_energy = 0.0;
            for (size_t i = 0; i < output[j].size(); ++i) {
                if (!std::isfinite(output[j][i])) {
                    std::cerr << "Nonfinite output: " << test.name << '/' << names[j] << '\n';
                    return 1;
                }
                const double delta = static_cast<double>(output[j][i]) - output[0][i];
                delta_energy += delta * delta;
            }
            const double diff = std::sqrt(delta_energy / kFrames);
            const double db = diff > 0.0 && rms[0] > 0.0 ? 20 * std::log10(diff / rms[0]) : -300;
            const std::string stem = std::string(test.name) + "_" + names[j];
            matched_gain[j] *= matched_safety;
            if (!WriteWav(directory / (stem + "_raw.wav"), output[j], raw_gain) ||
                !WriteWav(directory / (stem + "_matched.wav"), output[j], matched_gain[j])) {
                std::cerr << "Cannot write " << stem << '\n';
                return 1;
            }
            csv << test.name << ',' << names[j] << ',' << rms[j] << ',' << peak[j] << ','
                << Rms(output[j], 2 * kRate) << ',' << db << ',' << residual[j] << ',' << raw_gain
                << ',' << matched_gain[j] << '\n';
        }
    }
    if (!csv.good())
        return 1;
    std::cout << "Wrote 42 WAV comparisons and measurements.csv to " << directory << '\n';
    return 0;
}
