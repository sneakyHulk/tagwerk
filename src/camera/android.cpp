#include "../android/android.h"

#include <camera/NdkCameraCaptureSession.h>
#include <camera/NdkCameraDevice.h>
#include <camera/NdkCameraManager.h>
#include <camera/NdkCameraMetadata.h>
#include <media/NdkImageReader.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <format>
#include <fstream>
#include <iterator>
#include <optional>
#include <thread>
#include <utility>

#include "camera.h"
#include "clock.h"
#include "log.h"
#include "status.h"
#include "turned.h"

// Kamera über Camera2 aus dem NDK. Android liest hier nur Barcodes, Text wie am Mac gibt es ohne Java nicht.
namespace tagwerk {
	namespace {
		// Eigenschaften einer Kamera, werden am Ende wieder freigegeben
		struct Traits {
			ACameraMetadata* data = nullptr;
			Traits(ACameraManager* manager, const std::string& id) { ACameraManager_getCameraCharacteristics(manager, id.c_str(), &data); }
			~Traits() {
				if (data) ACameraMetadata_free(data);
			}
			Traits(const Traits&) = delete;
			Traits& operator=(const Traits&) = delete;
			ACameraMetadata_const_entry entry(std::uint32_t tag) const {
				ACameraMetadata_const_entry e{};
				if (!data || ACameraMetadata_getConstEntry(data, tag, &e) != ACAMERA_OK) e.count = 0;
				return e;
			}
			bool front() const {
				const auto e = entry(ACAMERA_LENS_FACING);
				return e.count && e.data.u8[0] == ACAMERA_LENS_FACING_FRONT;
			}
			int turned() const  // so weit ist der Sensor im Gehäuse gedreht
			{
				const auto e = entry(ACAMERA_SENSOR_ORIENTATION);
				return e.count ? e.data.i32[0] : 90;
			}
		};

		// Rückkameras zuerst
		std::vector<CameraDevice> listCameras(ACameraManager* manager) {
			std::vector<CameraDevice> back, front;
			ACameraIdList* ids = nullptr;
			if (ACameraManager_getCameraIdList(manager, &ids) != ACAMERA_OK || !ids) return {};
			for (int i = 0; i < ids->numCameras; ++i) {
				const std::string id = ids->cameraIds[i];
				auto& list = Traits(manager, id).front() ? front : back;
				const std::string name = &list == &front ? "Vorne" : "Hinten";
				list.push_back({id, list.empty() ? name : name + " " + std::to_string(list.size() + 1)});
			}
			ACameraManager_deleteCameraIdList(ids);
			back.insert(back.end(), front.begin(), front.end());
			return back;
		}

		bool allowed() {
			const android::Scope scope;
			return android::number(android::activity->clazz, "checkSelfPermission", "(Ljava/lang/String;)I", android::env()->NewStringUTF("android.permission.CAMERA")) == 0 && !android::failed();
		}

		void askPermission() {
			const android::Scope scope;
			JNIEnv* e = android::env();
			const jclass text = e->FindClass("java/lang/String");
			const jobjectArray list = e->NewObjectArray(1, text, e->NewStringUTF("android.permission.CAMERA"));
			const jclass cls = e->GetObjectClass(android::activity->clazz);
			e->CallVoidMethod(android::activity->clazz, e->GetMethodID(cls, "requestPermissions", "([Ljava/lang/String;I)V"), list, 1);
			android::failed();
		}

		bool focused() { return android::truth(android::activity->clazz, "hasWindowFocus", "()Z"); }

		int screenTurned()  // in Grad
		{
			const android::Scope scope;
			return android::number(android::object(android::activity->clazz, "getDisplay", "()Landroid/view/Display;"), "getRotation", "()I") * 90;
		}

		// Eigene Kopie eines Kamerabilds, richtig herum gedreht. Leer: Es ist nicht zu gebrauchen
		std::shared_ptr<const CameraImage> copyOf(const AImage* image, std::uint64_t timestamp, int turn) {
			std::int32_t w = 0, h = 0;
			struct {
				std::uint8_t* data = nullptr;
				int size = 0, row = 0, step = 0;  // Bytes: insgesamt, bis zur nächsten Zeile, bis zum nächsten Punkt
			} plane[3];                           // Grau, Blau, Rot
			if (AImage_getWidth(image, &w) != AMEDIA_OK || AImage_getHeight(image, &h) != AMEDIA_OK || w < 2 || h < 2) return nullptr;
			for (int i = 0; i < 3; ++i) {
				auto& p = plane[i];
				if (AImage_getPlaneData(image, i, &p.data, &p.size) != AMEDIA_OK || AImage_getPlaneRowStride(image, i, &p.row) != AMEDIA_OK || AImage_getPlanePixelStride(image, i, &p.step) != AMEDIA_OK) return nullptr;
				const int wide = i ? w / 2 : w, high = i ? h / 2 : h;
				if (p.size < p.row * (high - 1) + p.step * (wide - 1) + 1) return nullptr;
			}
			auto bytes = std::make_unique<std::uint8_t[]>(imageBytes(w, h));
			std::uint8_t* colors = turned(plane[0].data, w, h, plane[0].row, plane[0].step, turn, bytes.get());
			// Die Reihenfolge der Kamera behalten. Liegen die Farben jede für sich, dann wie üblich Blau zuerst.
			const ColorOrder order = plane[1].data == plane[2].data + 1 ? ColorOrder::RedBlue : ColorOrder::BlueRed;
			const auto &first = plane[order == ColorOrder::RedBlue ? 2 : 1], &second = plane[order == ColorOrder::RedBlue ? 1 : 2];
			turned(first.data, w / 2, h / 2, first.row, first.step, turn, colors, 2);
			turned(second.data, w / 2, h / 2, second.row, second.step, turn, colors + 1, 2);
			const bool side = turn % 180 != 0;
			return std::make_shared<const CameraImage>(CameraImage{side ? h : w, side ? w : h, timestamp, ColorMix::Bt601, std::move(bytes), order});
		}
	}  // namespace

	struct Camera::System {
		explicit System(const Camera& camera) : camera(camera), manager(ACameraManager_create()), control_thread([this] { control(); }) {}
		~System() {
			order({});
			quitting = true;
			++order_count;
			order_count.notify_all();
			control_thread.join();  // schließt die Kamera
			ACameraManager_delete(manager);
		}

		// Alles, was zu einer geöffneten Kamera gehört. Nur der Steuer-Thread fasst es an.
		struct Open {
			System* owner = nullptr;
			int generation = 0, sensor = 90;
			bool front = false;
			const Clock clock;
			AImageReader* reader = nullptr;
			ACameraDevice* device = nullptr;
			ACaptureSessionOutputContainer* outputs = nullptr;
			ACaptureSessionOutput* output = nullptr;
			ACameraOutputTarget* target = nullptr;
			ACaptureRequest* request = nullptr;
			ACameraCaptureSession* session = nullptr;
			ACameraDevice_StateCallbacks deviceEvents{};
			ACameraCaptureSession_stateCallbacks sessionEvents{};
			AImageReader_ImageListener listener{};

			~Open() {
				// Der Reihe nach, erst danach kommt sicher kein Bild mehr
				if (session) ACameraCaptureSession_close(session);
				if (device) ACameraDevice_close(device);
				if (request) ACaptureRequest_free(request);
				if (target) ACameraOutputTarget_free(target);
				if (output) ACaptureSessionOutput_free(output);
				if (outputs) ACaptureSessionOutputContainer_free(outputs);
				if (reader) {
					AImageReader_setImageListener(reader, nullptr);
					AImageReader_delete(reader);
				}
			}
		};

		// Auftrag an den Steuer-Thread. device: diese Kamera öffnen, leerer Text: die erste. Ohne: ausmachen
		struct Order {
			std::optional<std::string> device;
			int generation = 0;
		};
		void order(std::optional<std::string> device) {
			if (!device && status.state() == State::Off) return;
			const int generation = status.next(device ? State::Asking : State::Off);
			std::atomic_store(&waiting_order, std::make_shared<const Order>(Order{std::move(device), generation}));
			++order_count;
			order_count.notify_all();
		}
		void report(int generation, State state) { status.set(generation, state); }
		bool current(int generation) const { return status.current(generation); }

		void control() {
			std::unique_ptr<Open> open;
			for (int done = 0;;) {
				order_count.wait(done);
				if (quitting) break;
				done = order_count;
				const auto wanted = std::atomic_exchange(&waiting_order, {});
				if (!wanted)  // schon mit dem letzten Mal erledigt
					continue;
				const int generation = wanted->generation;
				open.reset();
				if (!wanted->device || !permission(generation)) continue;
				open = begin(*wanted->device, generation);
				if (!open) {
					logLine("Kamera konnte nicht gestartet werden");
					report(generation, State::Failed);
				}
			}
		}

		// Fragt bei Bedarf und wartet auf die Antwort. Eine Rückmeldung gibt es nur in Java, deshalb wird nachgesehen.
		bool permission(int generation) {
			if (allowed()) return true;
			askPermission();
			bool asked = false;  // die Frage war zu sehen
			auto since = std::chrono::steady_clock::now();
			while (current(generation)) {
				std::this_thread::sleep_for(std::chrono::milliseconds(100));
				if (allowed()) return true;
				if (!focused()) {
					asked = true;
					since = std::chrono::steady_clock::now();
				} else if (std::chrono::steady_clock::now() - since > std::chrono::milliseconds(asked ? 700 : 3000)) {
					logLine("Kamera: Zugriff nicht erlaubt");
					report(generation, State::Denied);
					return false;
				}
			}
			return false;
		}

		std::unique_ptr<Open> begin(std::string id, int generation) {
			if (id.empty()) {
				const auto all = listCameras(manager);
				if (all.empty()) return nullptr;
				id = all[0].id;
			}
			auto o = std::make_unique<Open>();
			o->owner = this;
			o->generation = generation;
			const Traits traits(manager, id);
			o->front = traits.front();
			o->sensor = traits.turned();

			// Größtes Bild bis 1920 Punkte. Mehr kostet nur Zeit und hilft beim Barcode nicht.
			int width = 640, height = 480;
			const auto sizes = traits.entry(ACAMERA_SCALER_AVAILABLE_STREAM_CONFIGURATIONS);
			for (std::uint32_t i = 0; i + 3 < sizes.count; i += 4) {
				const std::int32_t* s = sizes.data.i32 + i;
				if (s[0] == AIMAGE_FORMAT_YUV_420_888 && s[3] == ACAMERA_SCALER_AVAILABLE_STREAM_CONFIGURATIONS_OUTPUT && std::max(s[1], s[2]) <= 1920 && s[1] * s[2] > width * height) {
					width = s[1];
					height = s[2];
				}
			}
			ANativeWindow* window = nullptr;
			if (AImageReader_new(width, height, AIMAGE_FORMAT_YUV_420_888, 3, &o->reader) != AMEDIA_OK) return nullptr;
			o->listener = {o.get(), [](void* context, AImageReader* reader) {
				               Open& me = *static_cast<Open*>(context);
				               AImage* image = nullptr;
				               if (AImageReader_acquireLatestImage(reader, &image) != AMEDIA_OK || !image) return;
				               me.owner->onImage(me, image);
				               AImage_delete(image);
			               }};
			AImageReader_setImageListener(o->reader, &o->listener);
			if (AImageReader_getWindow(o->reader, &window) != AMEDIA_OK) return nullptr;

			// Nimmt eine andere App die Kamera, geht sie hier aus. Weiter geht es mit „Los“.
			o->deviceEvents = {o.get(),
			    [](void* context, ACameraDevice*) {
				    const Open& me = *static_cast<Open*>(context);
				    me.owner->report(me.generation, State::Failed);
			    },
			    [](void* context, ACameraDevice*, int error) {
				    const Open& me = *static_cast<Open*>(context);
				    logLine(std::format("Kamera meldet Fehler {}", error));
				    me.owner->report(me.generation, State::Failed);
			    }};
			const auto nothing = [](void*, ACameraCaptureSession*) {};
			o->sessionEvents = {o.get(), nothing, nothing, nothing};
			if (ACameraManager_openCamera(manager, id.c_str(), &o->deviceEvents, &o->device) != ACAMERA_OK || ACaptureSessionOutputContainer_create(&o->outputs) != ACAMERA_OK ||
			    ACaptureSessionOutput_create(window, &o->output) != ACAMERA_OK || ACaptureSessionOutputContainer_add(o->outputs, o->output) != ACAMERA_OK ||
			    ACameraDevice_createCaptureRequest(o->device, TEMPLATE_PREVIEW, &o->request) != ACAMERA_OK || ACameraOutputTarget_create(window, &o->target) != ACAMERA_OK || ACaptureRequest_addTarget(o->request, o->target) != ACAMERA_OK)
				return nullptr;
			const auto modes = traits.entry(ACAMERA_CONTROL_AF_AVAILABLE_MODES);
			const std::uint8_t sharp = ACAMERA_CONTROL_AF_MODE_CONTINUOUS_PICTURE;
			if (modes.count && std::find(modes.data.u8, modes.data.u8 + modes.count, sharp) != modes.data.u8 + modes.count) ACaptureRequest_setEntry_u8(o->request, ACAMERA_CONTROL_AF_MODE, 1, &sharp);
			if (ACameraDevice_createCaptureSession(o->device, o->outputs, &o->sessionEvents, &o->session) != ACAMERA_OK || ACameraCaptureSession_setRepeatingRequest(o->session, nullptr, 1, &o->request, nullptr) != ACAMERA_OK)
				return nullptr;
			logLine(std::format("Kamera {} öffnet, {} x {}", id, width, height));
			return o;
		}

		void onImage(const Open& o, const AImage* image) {
			if (!current(o.generation)) return;
			const int screen = screenTurned();
			const int turn = o.front ? (o.sensor + screen) % 360 : (o.sensor - screen + 360) % 360;
			if (const auto copy = copyOf(image, o.clock.now(), turn); copy && status.set(o.generation, State::Running)) std::atomic_load(&camera.images_subject)->get_observer().on_next(copy);
		}

		const Camera& camera;
		CameraStatus status;
		std::shared_ptr<const Order> waiting_order;  // nur der neueste zählt
		std::atomic<int> order_count = 0;            // so viele Aufträge gab es, darauf wartet der Steuer-Thread
		std::atomic<bool> quitting = false;
		ACameraManager* manager;
		std::thread control_thread;  // zuletzt, denn er benutzt alles darüber
	};

	Camera::Camera() : system(std::make_unique<System>(*this)) {}
	Camera::~Camera() = default;
	bool Camera::available() const { return true; }

	std::vector<CameraDevice> CameraDevices::find() {
		ACameraManager* manager = ACameraManager_create();
		const auto all = listCameras(manager);
		ACameraManager_delete(manager);
		return all;
	}

	Camera::State Camera::state() const { return system->status.state(); }
	void Camera::open(const std::string& deviceId) { system->order(deviceId); }
	void Camera::close() { system->order({}); }
}  // namespace tagwerk
