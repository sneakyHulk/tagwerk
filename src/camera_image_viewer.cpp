#include "camera_image_viewer.h"

#include <algorithm>
#include <string>
#include <utility>

#include "log.h"
#include "scanner/color.h"
#include "textures.h"

#if defined(__ANDROID__)
#include <GLES3/gl3.h>
#elif defined(__APPLE__)
#include <OpenGL/gl3.h>
#else
#define GL_GLEXT_PROTOTYPES
#include <GL/glcorearb.h>
#endif

namespace tagwerk {
	namespace {
#ifdef __ANDROID__
		const std::string kVersion = "#version 300 es\nprecision highp float;\n";
#else
		const std::string kVersion = "#version 150\n";
#endif
		// Ein Dreieck, das über das ganze Bild reicht
		const std::string kPoints = R"(
            out vec2 at;
            void main()
            {
                at = vec2(gl_VertexID == 1 ? 2.0 : 0.0, gl_VertexID == 2 ? 2.0 : 0.0);
                gl_Position = vec4(at * 2.0 - 1.0, 0.0, 1.0);
            })";
		const std::string kColors = R"(
            uniform sampler2D light, colors;
            uniform bool redFirst;
            uniform vec4 mixing; // Rot, Blau in Grün, Rot in Grün, Blau
            in vec2 at;
            out vec4 color;
            void main()
            {
                float y = texture(light, at).r;
                vec2 c = texture(colors, at).rg - 128.0 / 255.0;
                if (redFirst)
                    c = c.yx; // ab hier Blau, Rot
                color = vec4(y + mixing.x * c.y, y - mixing.y * c.x - mixing.z * c.y, y + mixing.w * c.x, 1.0);
            })";

		void add(GLuint program, GLenum kind, const std::string& code) {
			const std::string all = kVersion + code;
			const char* text = all.c_str();
			const GLuint shader = glCreateShader(kind);
			glShaderSource(shader, 1, &text, nullptr);
			glCompileShader(shader);
			glAttachShader(program, shader);
			glDeleteShader(shader);  // bleibt, solange das Programm ihn hat
		}
	}  // namespace

	void CameraImageViewer::clear() { std::atomic_store(&current_image, {}); }

	void CameraImageViewer::render() {
		const auto next = std::atomic_load(&current_image);
		if (next != uploaded_image) {
			uploaded_image = next;
			if (next && next->bytes) load();
		}
		const float full = next ? float(next->height) / float(next->width) : 9.f / 16;  // Höhe je Breite
		const ImVec2 room = ImGui::GetContentRegionAvail();
		const float width = std::max(100.f, room.x), height = std::max(100.f, room.y);
		const ImVec2 size{std::min(width, height / full), std::min(width * full, height)};
		const ImVec2 p = ImGui::GetCursorScreenPos(), end{p.x + size.x, p.y + size.y};
		if (next && target_texture)
			ImGui::GetWindowDrawList()->AddImageRounded(target_texture, p, end, {0, 0}, {1, 1}, IM_COL32_WHITE, 10);
		else
			ImGui::GetWindowDrawList()->AddRectFilled(p, end, ImGui::GetColorU32(ImGuiCol_FrameBg), 10);
		ImGui::Dummy(size);
	}

	void CameraImageViewer::prepare() {
		for (unsigned& part : part_textures) part = newTexture();
		target_texture = newTexture();
		glGenFramebuffers(1, &framebuffer);
		glGenVertexArrays(1, &vertex_array);
		shader_program = glCreateProgram();
		add(shader_program, GL_VERTEX_SHADER, kPoints);
		add(shader_program, GL_FRAGMENT_SHADER, kColors);
		glLinkProgram(shader_program);
		GLint good = 0;
		glGetProgramiv(shader_program, GL_LINK_STATUS, &good);
		if (!good) logLine("Vorschau: Der Shader geht hier nicht");
		glUseProgram(shader_program);
		glUniform1i(glGetUniformLocation(shader_program, "light"), 0);
		glUniform1i(glGetUniformLocation(shader_program, "colors"), 1);
	}

	void CameraImageViewer::load() {
		const CameraImage& image = *uploaded_image;
		GLint before = 0, view[4]{};
		glGetIntegerv(GL_FRAMEBUFFER_BINDING, &before);
		glGetIntegerv(GL_VIEWPORT, view);
		if (!shader_program) prepare();

		const int w = image.width, h = image.height;
		const auto fill = [&](int part, std::span<const std::uint8_t> bytes, int width, int height, GLint kept, GLenum format) {
			glActiveTexture(GLenum(GL_TEXTURE0 + part));
			glBindTexture(GL_TEXTURE_2D, part_textures[std::size_t(part)]);
			glTexImage2D(GL_TEXTURE_2D, 0, kept, width, height, 0, format, GL_UNSIGNED_BYTE, bytes.data());
		};
		glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
		glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
		fill(1, colorsOf(image), w / 2, h / 2, GL_RG8, GL_RG);
		fill(0, grayOf(image), w, h, GL_R8, GL_RED);  // zuletzt, danach ist wieder die erste Textur an der Reihe

		glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
		if (w != texture_width || h != texture_height) {
			glBindTexture(GL_TEXTURE_2D, target_texture);
			glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
			glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, target_texture, 0);
			glBindTexture(GL_TEXTURE_2D, part_textures[0]);
			texture_width = w;
			texture_height = h;
		}
		glViewport(0, 0, w, h);
		for (const GLenum off : {GL_BLEND, GL_SCISSOR_TEST, GL_DEPTH_TEST, GL_CULL_FACE}) glDisable(off);
		const scanner::Mixing m = scanner::mixingOf(image.mix);
		glUseProgram(shader_program);
		glUniform4f(glGetUniformLocation(shader_program, "mixing"), m.red, m.blueToGreen, m.redToGreen, m.blue);
		glUniform1i(glGetUniformLocation(shader_program, "redFirst"), image.order == ColorOrder::RedBlue);
		glBindVertexArray(vertex_array);
		glDrawArrays(GL_TRIANGLES, 0, 3);

		glBindVertexArray(0);
		glUseProgram(0);
		glBindFramebuffer(GL_FRAMEBUFFER, GLuint(before));
		glViewport(view[0], view[1], view[2], view[3]);
	}

	CameraImageViewer::~CameraImageViewer() {
		if (!shader_program) return;
		glDeleteTextures(GLsizei(part_textures.size()), part_textures.data());
		glDeleteTextures(1, &target_texture);
		glDeleteFramebuffers(1, &framebuffer);
		glDeleteVertexArrays(1, &vertex_array);
		glDeleteProgram(shader_program);
	}
}  // namespace tagwerk
