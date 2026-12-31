#include "cloud.h"

namespace tagwerk::cloud {
	std::unique_ptr<Storage> create(const CloudAccount& account, const std::string& token, const Http& http, const std::atomic<bool>& cancel, std::shared_ptr<Memory>& memory) {
		return pocketbase(account, token, http, cancel, memory);  // bisher die einzige Art
	}
}  // namespace tagwerk::cloud
