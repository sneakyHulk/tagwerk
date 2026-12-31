#include "scanner/scanner.h"

namespace tagwerk {
	template <typename Reader, typename Details, typename Viewer>
	Scanner<Reader, Details, Viewer>::~Scanner() {
		stop();
		video_save->wait();  // sonst wäre das Video kaputt, wenn das Programm endet
	}

	template <typename Reader, typename Details, typename Viewer>
	void Scanner<Reader, Details, Viewer>::start(const CameraDevice& device) {
		stop();
		buildStart();
		camera.start(device);
	}

	template <typename Reader, typename Details, typename Viewer>
	void Scanner<Reader, Details, Viewer>::stop() {
		++chain_number;  // was noch wartet, wird nicht mehr gelesen
		camera.stop();
		video_save->end();
		if (reading_finished.valid()) reading_finished.wait();
		viewer.clear();
	}

	template <typename Reader, typename Details, typename Viewer>
	void Scanner<Reader, Details, Viewer>::record(const std::string& path) {
		if (camera.state() != Camera::State::Running || !video_save->done()) return;
		video_save = std::make_shared<scanner::Save>(path);
		buildRecord();
	}

	template <typename Reader, typename Details, typename Viewer>
	void Scanner<Reader, Details, Viewer>::stopRecording() {
		if (!video_save->running()) return;
		video_save->end();
		buildStart();
	}

	template <typename Reader, typename Details, typename Viewer>
	void Scanner<Reader, Details, Viewer>::buildStart() {
		const int number = ++chain_number;  // die vorige Kette liest ab hier nicht mehr weiter
		const auto reader = std::make_shared<Reader>();
		const auto finished = std::make_shared<std::promise<void>>();
		const auto previous_finished = std::exchange(reading_finished, finished->get_future());
		const auto images_subject = std::make_shared<const rpp::subjects::serialized_publish_subject<std::shared_ptr<const CameraImage>>>();
		const auto images_stream = images_subject->get_observable();

		const auto details_stream = images_stream | rpp::operators::observe_on(rpp::schedulers::new_thread{})                                                                                            // ab hier im eigenen Thread
		                            | rpp::operators::take_while([this, number](const std::shared_ptr<const CameraImage>&) { return number == chain_number; })                                           //
		                            | rpp::operators::map([reader](const std::shared_ptr<const CameraImage>& image) { return std::make_shared<const Details>(reader->add(*image, image->timestamp)); })  //
		                            | rpp::operators::publish()  // einmal lesen, egal wie viele daran hängen
		                            | rpp::operators::ref_count();

		if constexpr (Reader::every_image)
			images_stream | rpp::operators::zip(details_stream)  // jedes Bild mit seinen Details
			    | rpp::operators::subscribe(viewer.receiver());
		else                                                                                                                                  // jedes Bild sofort, mit den neuesten Details
			images_stream | rpp::operators::with_latest_from(details_stream | rpp::operators::start_with(std::make_shared<const Details>()))  //
			    | rpp::operators::subscribe(viewer.receiver());

		details_stream | rpp::operators::subscribe(                                                                                       //
		                     [this](const std::shared_ptr<const Details>& details) { details_subject.get_observer().on_next(details); },  // für die Seite
		                     [finished] { finished->set_value(); });

		camera.connect(images_subject);                           // ab jetzt kommen die Bilder, die vorige Kette endet
		if (previous_finished.valid()) previous_finished.wait();  // höchstens das Bild, das er gerade liest
	}

	template <typename Reader, typename Details, typename Viewer>
	void Scanner<Reader, Details, Viewer>::buildRecord() {
		const int number = ++chain_number;  // die vorige Kette liest ab hier nicht mehr weiter
		const auto reader = std::make_shared<Reader>();
		const auto finished = std::make_shared<std::promise<void>>();
		const auto previous_finished = std::exchange(reading_finished, finished->get_future());
		const auto images_subject = std::make_shared<const rpp::subjects::serialized_publish_subject<std::shared_ptr<const CameraImage>>>();
		const auto images_stream = images_subject->get_observable();

		const auto details_stream = images_stream | rpp::operators::observe_on(rpp::schedulers::new_thread{})                                                                                            // ab hier im eigenen Thread
		                            | rpp::operators::take_while([this, number](const std::shared_ptr<const CameraImage>&) { return number == chain_number; })                                           //
		                            | rpp::operators::map([reader](const std::shared_ptr<const CameraImage>& image) { return std::make_shared<const Details>(reader->add(*image, image->timestamp)); })  //
		                            | rpp::operators::publish()  // einmal lesen, egal wie viele daran hängen
		                            | rpp::operators::ref_count();

		if constexpr (Reader::every_image)
			images_stream | rpp::operators::zip(details_stream)  // jedes Bild mit seinen Details
			    | rpp::operators::subscribe(viewer.receiver());
		else                                                                                                                                  // jedes Bild sofort, mit den neuesten Details
			images_stream | rpp::operators::with_latest_from(details_stream | rpp::operators::start_with(std::make_shared<const Details>()))  //
			    | rpp::operators::subscribe(viewer.receiver());

		details_stream | rpp::operators::subscribe(                                                                                       //
		                     [this](const std::shared_ptr<const Details>& details) { details_subject.get_observer().on_next(details); },  // für die Seite
		                     [finished] { finished->set_value(); });

		images_stream | rpp::operators::observe_on(rpp::schedulers::new_thread{})  //
		    | rpp::operators::subscribe([save = video_save](const std::shared_ptr<const CameraImage>& image) { save->add(image); }, [save = video_save] { save->finish(); });

		camera.connect(images_subject);                           // ab jetzt kommen die Bilder, die vorige Kette endet
		if (previous_finished.valid()) previous_finished.wait();  // höchstens das Bild, das er gerade liest
	}

	template class Scanner<BarcodeReader, BarcodeProgress, BarcodeImageViewer>;
	template class Scanner<NutritionReader, NutritionProgress, NutritionImageViewer>;
}  // namespace tagwerk
