#ifndef APP_HPP
#define APP_HPP

#include <SGE/engine.hpp>
#include <SGE/renderer/renderer2d.hpp>
#include <SGE/time/stopwatch.hpp>

#include "../../common.hpp"

struct CurrentTime {
    sge::Duration::Nanos time;
    float seconds;
    float minutes;
    float hours;
};

class App : public sge::IEngine {
public:
    explicit App(const ExampleConfig& config) : m_config(config) {}

protected:
    bool OnInit() override;
    void OnUpdate() override;
    void OnRender(const std::shared_ptr<sge::GlfwWindow> &window) override;

    void OnWindowResized(const std::shared_ptr<sge::GlfwWindow>& window, int width, int height) override {
        m_cameras[window->GetID()].set_viewport(sge::Size(width, height));
        m_ui_camera.set_viewport(sge::Size(width, height));
    }

private:
    void sync_time();

private:
    sge::Camera m_ui_camera;
    std::unordered_map<uint32_t, sge::Camera> m_cameras;
    std::shared_ptr<sge::Renderer2D> m_renderer;
    std::unique_ptr<sge::BatchGroup> m_draw_ctx;
    CurrentTime m_t;
    ExampleConfig m_config;
    bool m_paused = false;
};

#endif
