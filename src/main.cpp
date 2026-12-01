#include "gl/platform/init.hpp"
#include "gl/platform/window.hpp"
#include "gl/raii/shader.hpp"
#include "gl/raii/buffer.hpp"
#include "gl/raii/texture.hpp"
#include "gl/scene/debugCamera.hpp"
#include "gl/util/stopwatch.hpp"
#include "gl/raii/sampler.hpp"

#include "fastgltf/core.hpp"
#include "fastgltf/tools.hpp"

#include "glm/glm.hpp"
#include "glm/ext.hpp"

#include <vector>
#include <iostream>

struct submesh {
    std::vector<glm::vec3> vertices;
    std::vector<uint32_t> indices;
    gl::buffer vertexBuffer;
    gl::buffer indexBuffer;
};

int main(void) {

    gl::init(true);

    {
        gl::window window;
        window.create(1920, 1080, "labGL");
        glViewport(0, 0, window.getWidth(), window.getHeight());

        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_LESS);

        glEnable(GL_CULL_FACE);
        glCullFace(GL_BACK);
        glFrontFace(GL_CCW);

	fastgltf::Parser parser;
	auto data = fastgltf::GltfDataBuffer::FromPath("assets/models/DamagedHelmet.glb");

	auto asset = parser.loadGltf(data.get(), "assets/models", fastgltf::Options::None);

	std::vector<submesh> meshes;

	for (const auto& mesh : asset->meshes) {
	    for (const auto& primitive : mesh.primitives) {
		auto position = primitive.findAttribute("POSITION");
		if (position == primitive.attributes.end()) continue;

		const auto& accessor = asset->accessors[position->accessorIndex];
		submesh sm;
		sm.vertices.reserve(accessor.count);

		fastgltf::iterateAccessor<fastgltf::math::fvec3>(
		    asset.get(), accessor,
		    [&](fastgltf::math::fvec3 p) {
			sm.vertices.push_back(glm::vec3(p.x(), p.y(), p.z()));	    
			std::cout << p.x() << '\n';
		    }
		);

		meshes.push_back(std::move(sm));
	    }
	}

        glm::mat4 modelMatrix(1.0f);
        gl::buffer modelMatrixBuffer;
        modelMatrixBuffer.create(sizeof(glm::mat4), &modelMatrix);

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

                if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && event.button.button == SDL_BUTTON_RIGHT) mouseCaptured = window.captureMouse(true);
                if (event.type == SDL_EVENT_MOUSE_BUTTON_UP   && event.button.button == SDL_BUTTON_RIGHT) { mouseCaptured = false; window.captureMouse(false); }
                if (event.type == SDL_EVENT_WINDOW_FOCUS_LOST) { mouseCaptured = false; window.captureMouse(false); }

                if (event.type == SDL_EVENT_MOUSE_MOTION && mouseCaptured) cam.updateDirection(event.motion.xrel, -event.motion.yrel);
            }

            if (mouseCaptured) cam.updateOrigin(deltaTime);
            cam.apply(0);

            glClearColor(0.2f, 0.3f, 0.3f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

            modelMatrixBuffer.bind(gl::bufferTarget::UNIFORM_BUFFER, 1);

            simpleShader.use();

            //glDrawArrays(GL_TRIANGLES, 0, indexCount);
            
            window.swapBuffers();
        }
    }

    gl::quit();
    return 0;

}
