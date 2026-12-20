#include "Engine.h"

namespace stmb
{

// Placeholder: passes audio through. (The real engine replaces this file.)
struct Engine::Impl { Phase phase = Phase::zeroLatency; int quality = 0; EngineSettings settings; double t = 0.0, fs = 48000.0; };

Engine::Engine() : impl (std::make_unique<Impl>()) {}
Engine::~Engine() = default;
void Engine::prepare (double sampleRate, int, int) { impl->fs = sampleRate; }
void Engine::reset() noexcept {}
void Engine::setConfiguration (Phase p, int q) { impl->phase = p; impl->quality = q; }
Phase Engine::getPhase() const noexcept { return impl->phase; }
int Engine::getQuality() const noexcept { return impl->quality; }
int Engine::latencyFor (Phase, int, const EngineSettings&) const noexcept { return 0; }
int Engine::getLatencySamples() const noexcept { return 0; }
void Engine::setSettings (const EngineSettings& s) noexcept { impl->settings = s; }
void Engine::process (juce::AudioBuffer<float>&, const juce::AudioBuffer<float>*, int n) noexcept
{
    // moving meters so the window can be developed before the sound is ready
    impl->t += n / impl->fs;
    for (int b = 0; b < kMaxBands; ++b)
    {
        const auto& s = impl->settings.bands[(size_t) b];
        meters[(size_t) b].gainChangeDb.store (s.used && ! s.bypass ? -(0.25f + 0.3f * (float) std::abs (std::sin (impl->t * (2.0 + b)))) * s.rangeDb : 0.0f);
        meters[(size_t) b].levelDb.store (s.used ? -18.0f : -120.0f);
    }
}
float Engine::staticGainDb (float, const BandSettings&) noexcept { return 0.0f; }

} // namespace stmb
