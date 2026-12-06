#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace tsog {

// Media time is in seconds. The normalized time drives the continuous kernel;
// fps is a display hint and never quantizes continuous motion.
class Playback {
public:
	Playback(double duration, std::uint64_t frames, double rate, bool loop, bool discrete = false)
		: duration_(duration), frames_(frames), rate_(rate), loop_(loop),
		  playing_(duration > 0.0), discrete_(discrete) {}

	double seconds() const { return seconds_; }
	double normalized() const { return duration_ > 0.0 ? seconds_ / duration_ : 0.0; }
	double duration() const { return duration_; }
	std::uint64_t frames() const { return frames_; }
	double rate() const { return rate_; }
	bool loop() const { return loop_; }
	bool playing() const { return playing_; }

	std::uint64_t frame() const {
		if (frames_ <= 1) return 0;
		const double t = normalized();
		if (discrete_) return std::min(frames_ - 1, static_cast<std::uint64_t>(t * frames_));
		return static_cast<std::uint64_t>(std::round(t * (frames_ - 1)));
	}

	void setPlaying(bool value) {
		if (value && seconds_ == duration_) seconds_ = 0.0;
		playing_ = value && duration_ > 0.0;
	}
	void seek(double seconds) {
		if (std::isfinite(seconds)) seconds_ = std::clamp(seconds, 0.0, duration_);
	}
	void setRate(double value) {
		if (std::isfinite(value)) rate_ = std::clamp(value, 0.25, 4.0);
	}
	void setLoop(bool value) { loop_ = value; }

	void advance(double dt) {
		if (!playing_ || !std::isfinite(dt) || dt <= 0.0) return;
		double next = seconds_ + dt * rate_;
		if (next < duration_) {
			seconds_ = next;
		} else if (loop_) {
			seconds_ = std::fmod(next, duration_);
		} else {
			seconds_ = duration_;
			playing_ = false;
		}
	}

private:
	double seconds_ = 0.0;
	double duration_;
	std::uint64_t frames_;
	double rate_;
	bool loop_;
	bool playing_;
	bool discrete_;
};
} // namespace tsog
