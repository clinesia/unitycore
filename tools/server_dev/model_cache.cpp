#include "model_cache.h"
#include "model_consumer.h"
#include "pairing_pipe.h"

namespace unity::devlink {
namespace {
using Buffer = std::vector<std::uint8_t>;
constexpr auto catalogFile = L"catalog.bin";

Buffer download(const Exchange& exchange, std::uint8_t slot, std::size_t limit) {
    Buffer data;
    std::array<std::uint8_t, pipeBuffer> packet{};
    const auto deadline = GetTickCount64() + 60000;
    for (;;) {
        const auto request = fileRequest(slot, static_cast<std::uint32_t>(data.size()));
        const auto size = exchange(request, packet);
        require(GetTickCount64() < deadline && size >= 2 && size <= chunkSize + 1 &&
            packet[0] <= 1 && (!packet[0] || size == chunkSize + 1) &&
            size - 1 <= limit - data.size(), "invalid or oversized model download");
        data.insert(data.end(), packet.begin() + 1, packet.begin() + size);
        if (!packet[0]) return data;
    }
}

void checkDirectory(const fs::path& root) {
    const auto flags = GetFileAttributesW(root.c_str());
    require(flags != INVALID_FILE_ATTRIBUTES && (flags & FILE_ATTRIBUTE_DIRECTORY) &&
        !(flags & FILE_ATTRIBUTE_REPARSE_POINT), "unsafe model cache directory");
}

void publish(const fs::path& target, Bytes bytes) {
    Nonce nonce{};
    random(nonce);
    const auto temp = target.parent_path() / (security::ToHex(nonce) + ".tmp");
    Handle file(CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
    require(static_cast<bool>(file), "cannot create cache temporary file");
    DWORD written{};
    const bool complete = WriteFile(file.get(), bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) &&
        written == bytes.size() && FlushFileBuffers(file.get());
    file.reset();
    if (!complete || !MoveFileExW(temp.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(temp.c_str());
        throw std::runtime_error("cannot publish cache file");
    }
}
}

CacheResult syncModels(const fs::path& root, const Trust& pins, const Digest& digest,
    std::string_view message, const Exchange& exchange) {
    checkDirectory(root);
    const auto cache = root / L"model-cache";
    fs::create_directory(cache);
    checkDirectory(cache);
    const Handle lock(CreateFileW((cache / L"cache.lock").c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
        OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    require(static_cast<bool>(lock), "model cache is busy or unavailable");
    const auto limits = integration::CatalogLimits::development().file;
    const auto maxBundle = static_cast<std::size_t>(limits.max_manifest_bytes) + security::kSignatureSize;
    const auto index = cache / catalogFile;
    Trust trust;
    trust.catalogPublic = pins.catalogPublic;
    if (fs::exists(index)) {
        require(!(GetFileAttributesW(index.c_str()) & FILE_ATTRIBUTE_REPARSE_POINT), "unsafe cached catalog");
        trust.signedCatalog = readBounded(index, maxBundle);
        verifySignedCatalog(trust);
    }
    CacheResult result;
    if (trust.signedCatalog.empty() || trust.digest != digest) {
        const auto previous = trust.catalog.manifest_version;
        trust.signedCatalog = download(exchange, 0, maxBundle);
        verifySignedCatalog(trust);
        require(trust.digest == digest && trust.catalog.manifest_version > previous, "catalog digest or revision rejected");
        result.catalogDownloaded = true;
    }
    ModelConsumer consumer(trust.catalog, cache);
    const auto useFile = [&](std::uint8_t slot, security::FileRef& file) {
        file.path = file.sha256 + (slot % 2 ? ".dff" : ".txd");
        Buffer bytes;
        const auto status = security::LoadVerifiedFile(cache.wstring(), file, limits, bytes);
        if (status == security::Status::Ok) {
            ++result.hits;
            return;
        }
        require(status == security::Status::NotFound || status == security::Status::SizeMismatch ||
            status == security::Status::HashMismatch || status == security::Status::LimitExceeded,
            "unsafe or unreadable model cache entry");
        bytes = download(exchange, slot, static_cast<std::size_t>(file.size));
        Digest actual{};
        require(bytes.size() == file.size && security::Sha256(bytes, actual) == security::Status::Ok &&
            security::ToHex(actual) == file.sha256, "model file hash or size mismatch");
        publish(cache / file.path, bytes);
        ++result.downloads;
    };
    require(consumer.accept(message, useFile), "model selection or verified preparation failed");
    if (result.catalogDownloaded) publish(index, trust.signedCatalog);
    return result;
}
}
