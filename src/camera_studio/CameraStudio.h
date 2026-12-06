#pragma once

#include <memory>
class CameraStudioHost;

// 界面只依赖宿主能力接口，GPU 和编辑器内部状态由适配层管理。
class CameraStudio {
public:
    explicit CameraStudio(std::unique_ptr<CameraStudioHost> host);
    ~CameraStudio();
    void open();
    void close();
    void shutdown();
    bool isOpen() const;
    void update(float dt);
    bool handleDesktopInput();
    void render();
    void drawGui();

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
