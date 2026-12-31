#include "textures.h"

#include <cstdint>
#include <utility>
#include <vector>

#if defined(__ANDROID__)
#include <GLES3/gl3.h>
#elif defined(__APPLE__)
#include <OpenGL/gl3.h>
#else
#define GL_GLEXT_PROTOTYPES
#include <GL/glcorearb.h>
#endif

namespace tagwerk {
	unsigned newTexture() {
		GLuint texture = 0;
		glGenTextures(1, &texture);
		glBindTexture(GL_TEXTURE_2D, texture);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		return texture;
	}

	ImTextureID textureOf(const Frame& frame, ImTextureID old) {
		const GLuint texture = old ? GLuint(old) : newTexture();
		std::vector<std::uint8_t> rgba = frame.bgra;  // OpenGL ES kennt die Reihenfolge BGRA nicht
		for (std::size_t i = 0; i + 3 < rgba.size(); i += 4) {
			std::swap(rgba[i], rgba[i + 2]);
			rgba[i + 3] = 255;
		}
		glBindTexture(GL_TEXTURE_2D, texture);
		glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
		glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, frame.width, frame.height, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
		return ImTextureID(texture);
	}
}  // namespace tagwerk
