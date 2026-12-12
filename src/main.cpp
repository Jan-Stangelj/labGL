#include "gl/platform/init.hpp"
#include "gl/platform/window.hpp"
#include "gl/raii/sampler.hpp"
#include "gl/raii/shader.hpp"
#include "gl/scene/debugCamera.hpp"
#include "gl/scene/model.hpp"
#include "gl/util/stopwatch.hpp"
#include "glm/glm.hpp"

int main(void) {
  gl::init(true);

  {
    gl::window window;
    window.create(1920, 1080, "labGL");

    glViewport(0, 0, window.getWidth(), window.getHeight());

    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);

    glCullFace(GL_BACK);
    glFrontFace(GL_CCW);

    gl::model model;
    model.load("assets/models/DamagedHelmet.glb");

    gl::sampler sampler;
    sampler.bind(0);

    gl::debugCamera cam;

    gl::shader simpleShader;
    simpleShader.loadFromFile("assets/shaders/shader.vert", "assets/shaders/shader.frag");

    gl::stopwatch time;
    double deltaTime = 0.0;
    bool mouseCaptured = false;
    bool running = true;
    while (running) {
      deltaTime = time.get();
      time.reset();

      SDL_Event event;
      while (SDL_PollEvent(&event)) {
        if (event.type == SDL_EVENT_QUIT || event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) running = false;

        if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && event.button.button == SDL_BUTTON_RIGHT)
          mouseCaptured = window.captureMouse(true);
        if (event.type == SDL_EVENT_MOUSE_BUTTON_UP && event.button.button == SDL_BUTTON_RIGHT) {
          mouseCaptured = false;
          window.captureMouse(false);
        }
        if (event.type == SDL_EVENT_WINDOW_FOCUS_LOST) {
          mouseCaptured = false;
          window.captureMouse(false);
        }

        if (event.type == SDL_EVENT_MOUSE_MOTION && mouseCaptured)
          cam.updateDirection(event.motion.xrel, -event.motion.yrel);
      }

      if (mouseCaptured) cam.updateOrigin(deltaTime);
      cam.apply(0);

      glClearColor(0.2f, 0.3f, 0.3f, 1.0f);
      glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

      simpleShader.use();
      model.draw();

      window.swapBuffers();
    }
  }

  gl::quit();
  return 0;
}
