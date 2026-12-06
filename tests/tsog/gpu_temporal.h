// Uses the same CUDA driver context, upload and launch helpers as the mixed-scene GPU test.
template<class T>
T readDevice(const T* value) {
    T result;
    check(cuMemcpyDtoH(&result, reinterpret_cast<CUdeviceptr>(value), sizeof(result)));
    return result;
}

void testTemporalGpu(CUmodule evaluator, CUmodule gaussians) {
    uint32_t count = 1, frame = 0;
    float t = .75f;
    auto base = upload<vec3>({{0,0,-2}});
    auto velocity = upload<vec3>({{1,0,0}});
    auto opacity = upload<float>({.8f});
    auto centerTime = upload<float>({.5f});
    auto sigma = upload<float>({.25f});
    uint16_t* frameIds = nullptr;
    auto position = upload<vec3>({{0,0,0}});
    auto alpha = upload<float>({0});
    auto flags = upload<uint32_t>({0});
    auto evaluate = [&] {
        launch(evaluator, "evaluateTsog", 1, 32, {&count, &t, &frame, &base, &velocity, &opacity,
            &centerTime, &sigma, &frameIds, &position, &alpha, &flags});
    };
    evaluate();
    vec3 moved = readDevice(position);
    float expectedAlpha = .8f * std::exp(-.5f);
    if (std::abs(moved.x - .25f) > 1e-6f || std::abs(readDevice(alpha) - expectedAlpha) > 1e-6f)
        throw std::runtime_error("incorrect Gaussian position or opacity one sigma after center");

    GaussianData model{};
    model.count = 1;
    model.position = position;
    model.flags = flags;
    model.scale = upload<vec3>({{.3f,.25f,.2f}});
    model.quaternion = upload<vec4>({{1,0,0,0}});
    model.tsogDC = upload<vec3>({{-3,3,3}});
    model.tsogOpacity = alpha;
    model.shDegree = 1;
    model.tsogShLabels = upload<uint16_t>({1});
    model.tsogShPalette = upload<vec3>({{0,0,0},{0,0,0},{0,0,0}, {0,0,0},{-1,1,0},{0,0,1}});
    // Leave the legacy baked color, expanded SH and SH cache pointers null:
    // both renders have to use the actual temporal data.
    ColorCorrection correction{};
    CommonLaunchArgs args{};
    args.uniforms.splatSize = 1.f;
    args.uniforms.frameCount = 7;
    RenderTarget target{};
    target.width = target.height = 128;
    target.view = mat4(1);
    target.proj = mat4(1);
    target.proj[2][3] = -1;
    target.proj[3][3] = 0;

    auto visible = upload<uint32_t>({0});
    auto fragments = upload<uint32_t>({0});
    auto perSplat = upload<uint32_t>({0});
    auto depths = upload<float>({0});
    auto stage = upload<StageData>({StageData{}});
    auto ordering = upload<uint32_t>({0});
    auto project = [&] {
        check(cuMemsetD32(CUdeviceptr(visible), 0, 1));
        launch(gaussians, "kernel_stageSplats", 1, 32, {&args, &target, &correction, &model, &visible,
            &fragments, &perSplat, &depths, &stage, &ordering});
        return readDevice(visible);
    };
    for (float cameraX : {0.f, .5f}) {
        target.view[3][0] = -cameraX;
        target.isRight = cameraX != 0.f;
        if (project() != 1) throw std::runtime_error("visible temporal Gaussian was not staged");
        auto staged = readDevice(stage);
        vec3 dir = glm::normalize(moved - vec3(cameraX,0,0));
        vec4 expected{.5f - 3.f*.28209479f - dir.z*.48860251f, .5f + 3.f*.28209479f + dir.z*.48860251f,
            .5f + 3.f*.28209479f - dir.x*.48860251f, expectedAlpha};
        for (int channel = 0; channel < 4; ++channel) {
            int actual = (staged.color >> (channel * 8)) & 255;
            float decoded = channel == 3 ? float(actual) : std::ldexp(float(actual), int(staged.flags >> 24));
            if (std::abs(decoded - expected[channel] * 255.f) > 2.1f)
                throw std::runtime_error("TSOG SH, signed DC or dynamic opacity was incorrectly staged");
        }
        target.framebuffer = upload(std::vector<uint64_t>(128 * 128, background));
        auto tiles = upload(std::vector<Tile>(64));
        uint32_t threshold = 1000;
        launch(gaussians, "kernel_render_gaussians", 64, 256, {&args, &target, &tiles,
            &ordering, &stage, &threshold});
        int x = staged.imgPos_encoded.x / 10, y = staged.imgPos_encoded.y / 10;
        uint32_t pixel = uint32_t(readDevice(target.framebuffer + y * 128 + x));
        int blueChannel = (pixel >> 16) & 255;
        if (std::abs(blueChannel - expected.b * expected.a * 255.f) > 3.f)
            throw std::runtime_error("bright TSOG channel clipped before translucent composition");
    }

    // The discrete representation can include retained translation, but its position is static.
    centerTime = sigma = nullptr;
    frameIds = upload<uint16_t>({2});
    evaluate();
    if (project() != 0 || readDevice(alpha) != 0 || readDevice(flags) != FLAGS_DELETED)
        throw std::runtime_error("inactive discrete Gaussian was staged");
    frame = 2;
    evaluate();
    if (project() != 1 || readDevice(position).x != 0 || std::abs(readDevice(alpha) - .8f) > 1e-6f)
        throw std::runtime_error("active discrete Gaussian did not retain its position and opacity");
}
