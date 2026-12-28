#include <winsock2.h>

#include "server_dev/pairing_pipe.h"
#include "server_dev/client_bridge.h"
#include "server_dev/host_identity.h"
#include "server_dev/model_cache.h"
#ifdef UNITYCORE_WIN32_REMOTE
#include "server_dev/remote_tls.h"
#endif
#include <array>
#include <iostream>
#include <cstring>
#include <stdexcept>
#include <utility>

// Server identity probe and local simulated enhanced consumer.
namespace {
using namespace unity::devlink;
constexpr unsigned short port = 17778;
constexpr std::string_view domain = "UNITYCORE-DEV-LINK-PROBE-1";

struct Winsock {
    Winsock() {
        WSADATA data{};
        require(WSAStartup(MAKEWORD(2, 2), &data) == 0, "cannot initialize Winsock");
    }
    ~Winsock() { WSACleanup(); }
};

class Socket {
public:
    explicit Socket(SOCKET value = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP)) : value_(value) {
        require(value_ != INVALID_SOCKET, "cannot open loopback socket");
    }
    ~Socket() { if (value_ != INVALID_SOCKET) closesocket(value_); }
    Socket(const Socket&) = delete;
    Socket& operator=(const Socket&) = delete;
    SOCKET get() const noexcept { return value_; }
    SOCKET release() noexcept { return std::exchange(value_, INVALID_SOCKET); }

    void wait(bool sending, ULONGLONG deadline) const {
        const auto now = GetTickCount64();
        require(now < deadline, "loopback exchange timed out");
        const auto remaining = static_cast<long>(deadline - now);
        timeval timeout{remaining / 1000, (remaining % 1000) * 1000};
        fd_set ready;
        FD_ZERO(&ready);
        FD_SET(value_, &ready);
        require(select(0, sending ? nullptr : &ready, sending ? &ready : nullptr, nullptr, &timeout) == 1,
            "loopback socket failed or timed out");
    }

    void write(Bytes bytes, ULONGLONG deadline) const {
        while (!bytes.empty()) {
            wait(true, deadline);
            const auto sent = send(value_, reinterpret_cast<const char*>(bytes.data()), static_cast<int>(bytes.size()), 0);
            require(sent > 0, "loopback send failed");
            bytes = bytes.subspan(static_cast<std::size_t>(sent));
        }
    }

    void read(std::span<std::uint8_t> bytes, ULONGLONG deadline) const {
        while (!bytes.empty()) {
            wait(false, deadline);
            const auto received = recv(value_, reinterpret_cast<char*>(bytes.data()), static_cast<int>(bytes.size()), 0);
            require(received > 0, "loopback peer closed or truncated the response");
            bytes = bytes.subspan(static_cast<std::size_t>(received));
        }
    }
private:
    SOCKET value_;
};

sockaddr_in loopback() noexcept {
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = htons(port);
    return address;
}

void serve(const Trust& trust, const fs::path& keyPath) {
    auto key = readBounded(keyPath, uc::signing::kPrivateKeyBlobSize);
    std::vector<std::uint8_t> publicKey;
    require(uc::signing::PublicFromPrivate(key, publicKey) == security::Status::Ok && publicKey == trust.sessionPublic,
        "session private key does not match development session trust");
    const Socket listener;
    const BOOL exclusive = TRUE;
    require(setsockopt(listener.get(), SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&exclusive),
        sizeof(exclusive)) == 0, "cannot reserve the development listener");
    const auto address = loopback();
    require(bind(listener.get(), reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == 0 &&
        listen(listener.get(), 1) == 0, "cannot bind 127.0.0.1:17778");
    std::cout << "dev_link_listening 127.0.0.1:17778\n" << std::flush;
    listener.wait(false, GetTickCount64() + 30000);
    const Socket peer(accept(listener.get(), nullptr, nullptr));
    const auto deadline = GetTickCount64() + 5000;
    Nonce challenge{};
    SessionId session{};
    Signature signature{};
    peer.read(challenge, deadline);
    random(session);
    const auto input = proofInput(challenge, session, trust.digest, domain);
    const auto status = uc::signing::Sign(key, input, signature);
    SecureZeroMemory(key.data(), key.size());
    require(status == security::Status::Ok, "cannot sign the development session proof");
    peer.write(session, deadline);
    peer.write(signature, deadline);
    std::cout << "dev_link_proof_sent\n";
}

void check(const Trust& trust) {
    const Socket peer;
    const auto address = loopback();
    require(connect(peer.get(), reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == 0,
        "cannot connect to 127.0.0.1:17778");
    const auto deadline = GetTickCount64() + 5000;
    Nonce challenge{};
    SessionId session{};
    Signature signature{};
    random(challenge);
    peer.write(challenge, deadline);
    require(shutdown(peer.get(), SD_SEND) == 0, "cannot finish the development challenge");
    peer.read(session, deadline);
    peer.read(signature, deadline);
    require(security::VerifySignature(trust.sessionPublic, proofInput(challenge, session, trust.digest, domain), signature) ==
        security::Status::Ok, "server proof rejected for the pinned key, challenge and catalog");
    std::cout << "dev_link_authenticated catalog_sha256=" << security::ToHex(trust.digest) << '\n';
}

HANDLE connectPairingPipe() {
    const auto deadline = GetTickCount64() + loginTimeout;
    do {
        const auto pipe = CreateFileW(pipeName, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
            SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
        if (pipe != INVALID_HANDLE_VALUE) return pipe;
        const auto error = GetLastError();
        require(error == ERROR_PIPE_BUSY || error == ERROR_FILE_NOT_FOUND,
            "cannot open the protected development pairing pipe");
        Sleep(25);
    } while (GetTickCount64() < deadline);
    throw std::runtime_error("timed out waiting for the development pairing pipe");
}

template<class Send, class Receive>
void consume(const Trust& trust, std::string_view purpose, const fs::path* modelRoot, Send send, Receive receive) {
    Nonce nonce{};
    random(nonce);
    require(send(nonce), "cannot send the authentication challenge");
    std::array<std::uint8_t, pipeBuffer> packet{};
    require(receive(packet) == sizeof(PairingProof), "malformed pairing proof");
    PairingProof proof{};
    std::memcpy(&proof, packet.data(), sizeof(proof));
    auto digest = trust.digest;
    if (modelRoot) {
        require(send(textBytes("D")) && receive(packet) == digest.size(), "missing catalog digest");
        std::copy_n(packet.begin(), digest.size(), digest.begin());
    }
    require(security::VerifySignature(trust.sessionPublic,
        proofInput(nonce, proof.session, digest, purpose, proof.challenge),
        proof.signature) == security::Status::Ok, "pairing server proof rejected");
    std::cout << "pairing_code " << security::ToHex(proof.challenge) << '\n' << std::flush;
    const auto poll = [&](auto accept, std::string_view request) {
        std::string previous;
        for (;;) {
            require(send(textBytes(request)), "pairing session closed");
            const auto size = receive(packet);
            const std::string message(reinterpret_cast<const char*>(packet.data()), size);
            if (message != previous) {
                require(accept(message), "invalid or withdrawn assignment session");
                std::cout << message << std::flush;
                previous = message;
            }
            Sleep(100);
        }
    };
    if (modelRoot) {
        bool paired = false;
        poll([&](std::string_view message) {
            if (paired) return false;
            if (message == "pending\n") return true;
            const auto result = syncModels(*modelRoot, trust, digest, message, [&](Bytes request, auto& response) {
                require(send(request), "model download interrupted");
                return receive(response);
            });
            paired = true;
            std::cout << "model_cache catalog=" << (result.catalogDownloaded ? "downloaded" : "cached")
                      << " downloads=" << result.downloads << " hits=" << result.hits << '\n';
            return true;
        }, modelRequest);
    } else {
        ClientBridge bridge(trust.catalog, proof.session);
        poll([&](std::string_view message) { return bridge.accept(message); }, "?");
    }
}

void pair(const Trust& trust, const fs::path* modelRoot) {
    const Handle peer(connectPairingPipe());
    DWORD mode = PIPE_READMODE_MESSAGE | PIPE_NOWAIT;
    require(SetNamedPipeHandleState(peer.get(), &mode, nullptr, nullptr), "cannot configure the pairing pipe");
    consume(trust, pairingDomain, modelRoot, [&](Bytes message) { return writeMessage(peer.get(), message); },
        [&](auto& packet) { return readReply(peer.get(), packet); });
}

#ifdef UNITYCORE_WIN32_REMOTE
std::string networkArgument(std::wstring_view value) {
    require(!value.empty() && value.size() <= 253 && std::all_of(value.begin(), value.end(), [](wchar_t c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '.';
    }), "invalid development endpoint argument");
    std::string ascii;
    ascii.reserve(value.size());
    for (const auto character : value) ascii.push_back(static_cast<char>(character));
    return ascii;
}

void remotePair(const Trust& trust, wchar_t** argv, const fs::path* modelRoot) {
    const auto host = networkArgument(argv[3]);
    const auto remotePort = checkedPort(networkArgument(argv[4]));
    const auto expectedName = networkArgument(argv[5]);
    const auto context = tlsContext(false, argv[6], argv[7], argv[8]);
    const Winsock network;
    Socket peer;
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(remotePort);
    require(InetPtonA(AF_INET, host.c_str(), &address.sin_addr) == 1, "an explicit development IPv4 address is required");
    u_long nonblocking = 1;
    require(ioctlsocket(peer.get(), FIONBIO, &nonblocking) == 0, "cannot configure development socket");
    const auto connectDeadline = GetTickCount64() + loginTimeout;
    if (connect(peer.get(), reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0) {
        require(WSAGetLastError() == WSAEWOULDBLOCK, "development endpoint connection failed");
        fd_set ready, failed;
        FD_ZERO(&ready);
        FD_ZERO(&failed);
        FD_SET(peer.get(), &ready);
        FD_SET(peer.get(), &failed);
        timeval timeout{static_cast<long>(loginTimeout / 1000), 0};
        int error = 0;
        int size = sizeof(error);
        require(select(0, nullptr, &ready, &failed, &timeout) > 0 && FD_ISSET(peer.get(), &ready) &&
            getsockopt(peer.get(), SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&error), &size) == 0 && !error,
            "development endpoint connection failed or timed out");
    }
    RemoteChannel channel;
    require(channel.attach(peer.release(), context.get(), false, expectedName.c_str()), "cannot start development TLS");
    for (;;) {
        const auto status = channel.handshake();
        if (status == ReadStatus::Ready) break;
        require(status == ReadStatus::Pending && GetTickCount64() < connectDeadline, "development TLS authentication failed or timed out");
        Sleep(10);
    }
    consume(trust, remotePairingDomain, modelRoot, [&](Bytes message) { return channel.write(message); },
        [&](auto& packet) {
            const auto deadline = GetTickCount64() + loginTimeout;
            for (;;) {
                std::size_t size = 0;
                const auto status = channel.read(packet, size);
                if (status == ReadStatus::Ready) return size;
                require(status == ReadStatus::Pending && GetTickCount64() < deadline, "remote pairing session closed or timed out");
                Sleep(10);
            }
        });
}
#endif
}

int wmain(int argc, wchar_t** argv) {
    try {
        const auto mode = argc > 1 ? std::wstring_view(argv[1]) : std::wstring_view{};
        if (mode == L"host-check" && argc == 3) {
            require(matchesHostFiles(argv[2]), "stock host file or GTA draw-site mismatch");
            std::cout << "stock_host_files_verified rendering_disabled\n";
            return 0;
        }
        const bool server = mode == L"serve" && argc == 4;
        const bool pairing = (mode == L"pair" || mode == L"pair-models") && argc == 3;
#ifdef UNITYCORE_WIN32_REMOTE
        const bool remote = (mode == L"remote" || mode == L"remote-models") && argc == 9;
#else
        const bool remote = false;
#endif
        if (!server && !pairing && !remote && !(mode == L"check" && argc == 3)) {
            std::cerr << "Usage: UnityCoreDevLink serve CATALOG_DIR SESSION_KEY | check CATALOG_DIR | pair|pair-models CATALOG_DIR\n";
            std::cerr << "       UnityCoreDevLink host-check GAME_DIR\n";
#ifdef UNITYCORE_WIN32_REMOTE
            std::cerr << "       UnityCoreDevLink remote|remote-models CATALOG_DIR IPV4 PORT SERVER_DNS SERVER_CA CLIENT_CERT CLIENT_KEY\n";
#endif
            return 2;
        }
        const fs::path root(argv[2]);
        const auto* modelRoot = (mode == L"pair-models" || mode == L"remote-models") ? &root : nullptr;
        const auto trust = modelRoot ? loadPins(root) : loadTrust(root);
        if (pairing || remote) {
            try {
#ifdef UNITYCORE_WIN32_REMOTE
                if (remote) remotePair(trust, argv, modelRoot);
                else
#endif
                    pair(trust, modelRoot);
            }
            catch (...) {
                std::cout << "stock_fallback\n" << std::flush;
                throw;
            }
        }
        const Winsock network;
        if (server) serve(trust, argv[3]);
        else check(trust);
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "dev_link_failed " << e.what() << '\n';
        return 1;
    }
}
