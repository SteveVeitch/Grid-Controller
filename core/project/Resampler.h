// Story 44 (Epic 3): the project's own 4-tap Catmull-Rom resampler. Replaces
// the toolkit's interpolator at the stream-cache mint (Importer) and the sample
// pool hydration, and reproduces the story-40 resampled fixtures bit for bit.
#pragma once

namespace gc
{
// Stateful per-channel resampler: one instance per channel, sequential calls
// consume the input left to right and return the number of input samples used
// (the streaming mint advances its sliding window by that count).
//
// Output alignment: the curve is evaluated between the two middle taps, so at
// speedRatio 1.0 the output is the input delayed by 2 samples (two leading
// zeros, the last two inputs are look-ahead only).
class CatmullRomResampler final
{
public:
    CatmullRomResampler() noexcept { reset(); }

    void reset() noexcept
    {
        last_[0] = last_[1] = last_[2] = last_[3] = 0.0f;
        idx_ = 0;
        pos_ = 1.0;
    }

    // `speedRatio` is input samples per output sample. Writes
    // `numOutputSamples` samples and returns how many input samples were
    // consumed from `input`.
    int process (double speedRatio, const float* input, float* output, int numOutputSamples) noexcept
    {
        int used = 0;
        for (int i = 0; i < numOutputSamples; ++i)
        {
            while (pos_ >= 1.0)
            {
                last_[idx_] = input[used++];
                idx_ = (idx_ + 1) & 3;
                pos_ -= 1.0;
            }

            const float off = static_cast<float> (pos_);
            const float y0 = last_[idx_];
            const float y1 = last_[(idx_ + 1) & 3];
            const float y2 = last_[(idx_ + 2) & 3];
            const float y3 = last_[(idx_ + 3) & 3];

            const float h0 = 0.5f * y0;
            const float h3 = 0.5f * y3;
            const float c1 = (0.5f * y2) - h0;
            const float c2 = (y0 + 2.0f * y2) - (h3 + 2.5f * y1);
            const float c3 = (h3 + 1.5f * y1) - (h0 + 1.5f * y2);
            output[i] = y1 + off * (c1 + off * (c2 + off * c3));

            pos_ += speedRatio;
        }
        return used;
    }

private:
    float last_[4] {};
    double pos_ = 1.0;
    int idx_ = 0;
};
} // namespace gc
