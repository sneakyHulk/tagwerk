#pragma once

#include <imgui.h>

#include <array>

#include "camera.h"

namespace tagwerk {
	// Zeigt immer das neueste Kamerabild. Die Farben rechnet ein Shader auf der Grafikkarte aus YUV aus.
	class CameraImageViewer {
	   public:
		CameraImageViewer() = default;
		virtual ~CameraImageViewer();
		CameraImageViewer(const CameraImageViewer&) = delete;
		CameraImageViewer& operator=(const CameraImageViewer&) = delete;

		// Empfänger für die Kette, ersetzt immer current_image. Der Viewer muss länger leben als die Kette
		auto receiver() {
			return [this](const std::shared_ptr<const CameraImage>& image) { std::atomic_store(&current_image, image); };
		}

		// Füllt den Platz, der da ist, immer mit dem ganzen Bild.
		// Danach liefert ImGui::GetItemRectMin(), wo es steht.
		virtual void render();
		virtual void clear();  // zeigt nichts mehr, erst wenn kein Bild mehr kommt

		std::shared_ptr<const CameraImage> current_image;  // leer: noch keines. Kommt aus einem anderen Thread, darum immer mit std::atomic_load lesen

	   private:
		void prepare();  // beim ersten Bild
		void load();     // bringt uploaded_image auf die Grafikkarte

		std::shared_ptr<const CameraImage> uploaded_image;  // liegt schon auf der Grafikkarte
		std::array<unsigned, 2> part_textures{};            // Helligkeit, Farben
		unsigned target_texture = 0, framebuffer = 0, vertex_array = 0, shader_program = 0;
		int texture_width = 0, texture_height = 0;
	};
}  // namespace tagwerk
