// All source attributes stay on the device. Share the evaluated positions and
// opacity across the desktop, stereo, and Camera Studio views of this frame.
extern "C" __global__ void evaluateTsog(unsigned count, float t, unsigned frame,
	const float3* basePosition, const float3* velocity, const float* baseOpacity,
	const float* center, const float* sigma, const unsigned short* frameIds,
	float3* outPosition, float* outOpacity, unsigned* flags) {
	unsigned i = blockIdx.x * blockDim.x + threadIdx.x;
	if (i >= count) return;
	float alpha = baseOpacity[i];
	if (frameIds && frameIds[i] != frame) alpha = 0.0f;
	float3 position = basePosition[i];
	if (center) {
		float delta = t - center[i];
		float z = delta / sigma[i];
		alpha *= expf(-0.5f * z * z);
		if (velocity) {
			position.x += velocity[i].x * delta;
			position.y += velocity[i].y * delta;
			position.z += velocity[i].z * delta;
		}
	}
	outPosition[i] = position;
	outOpacity[i] = alpha;
	flags[i] = alpha == 0.0f ? 8u : 0u; // FLAGS_DELETED: exclude invisible rows from solid/point modes and camera samples.
}
