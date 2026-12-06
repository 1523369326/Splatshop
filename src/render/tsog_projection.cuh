#pragma once

// Major axis of the anti-aliased, symmetric screen-space covariance.
// The eigenvalue floor applies to the eigenvalues themselves: flooring the
// discriminant would give a circular Gaussian two different radii.
inline glm::vec2 tsogProjectedAxes(float a, float b, float d, float& major, float& minor) {
    const float mid = 0.5f * a + 0.5f * d;
    const float delta = hypotf(0.5f * (a - d), b);
    major = fmaxf(mid + delta, 0.1f);
    minor = fmaxf(mid - delta, 0.1f);
    if (fabsf(b) <= 1e-6f) return a >= d ? glm::vec2(1, 0) : glm::vec2(0, 1);
    const float y = major - a;
    return glm::vec2(b, y) / hypotf(b, y);
}
