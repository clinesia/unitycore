#pragma once

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif
#include "pairing_protocol.h"
#include <openssl/err.h>
#include <openssl/ssl.h>
#include <openssl/x509v3.h>
#include <algorithm>
#include <charconv>
#include <chrono>
#include <memory>

namespace unity::devlink {
inline unsigned short checkedPort(std::string_view text) {
    unsigned short port = 0;
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), port);
    require(parsed.ec == std::errc{} && parsed.ptr == text.data() + text.size() && port,
        "invalid development port");
    return port;
}

inline std::uint64_t monotonicMillis() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

using TlsContext = std::unique_ptr<SSL_CTX, decltype(&SSL_CTX_free)>;

inline TlsContext tlsContext(bool server, const fs::path& ca, const fs::path& certificate, const fs::path& key) {
    TlsContext ctx(SSL_CTX_new(server ? TLS_server_method() : TLS_client_method()), SSL_CTX_free);
    require(ctx && SSL_CTX_set_min_proto_version(ctx.get(), TLS1_3_VERSION) &&
        SSL_CTX_set_max_proto_version(ctx.get(), TLS1_3_VERSION), "cannot initialize TLS 1.3");
    SSL_CTX_set_options(ctx.get(), SSL_OP_NO_TICKET | SSL_OP_NO_RENEGOTIATION);
    SSL_CTX_set_session_cache_mode(ctx.get(), SSL_SESS_CACHE_OFF);
    if (server) require(SSL_CTX_set_num_tickets(ctx.get(), 0) == 1, "cannot disable development TLS tickets");
    SSL_CTX_set_verify(ctx.get(), SSL_VERIFY_PEER | (server ? SSL_VERIFY_FAIL_IF_NO_PEER_CERT : 0), nullptr);
    SSL_CTX_set_default_passwd_cb(ctx.get(), [](char*, int, int, void*) { return 0; });
    require(SSL_CTX_load_verify_locations(ctx.get(), ca.string().c_str(), nullptr) == 1 &&
        SSL_CTX_use_certificate_chain_file(ctx.get(), certificate.string().c_str()) == 1 &&
        SSL_CTX_use_PrivateKey_file(ctx.get(), key.string().c_str(), SSL_FILETYPE_PEM) == 1 &&
        SSL_CTX_check_private_key(ctx.get()) == 1, "development TLS trust or identity rejected");
    return ctx;
}

#ifdef _WIN32
using TlsSocket = SOCKET;
inline constexpr TlsSocket invalidTlsSocket = INVALID_SOCKET;
inline void closeTlsSocket(TlsSocket socket) { closesocket(socket); }
#else
using TlsSocket = int;
inline constexpr TlsSocket invalidTlsSocket = -1;
inline void closeTlsSocket(TlsSocket socket) { close(socket); }

// Avoid SIGPIPE on server writes without changing process-wide signal handling.
inline BIO_METHOD* linuxSocketBio() {
    static const std::unique_ptr<BIO_METHOD, decltype(&BIO_meth_free)> method([] {
        auto* bio = BIO_meth_new(BIO_get_new_index() | BIO_TYPE_SOURCE_SINK, "UnityCore nonblocking socket");
        if (bio && BIO_meth_set_write(bio, [](BIO* channel, const char* data, int size) {
            BIO_clear_retry_flags(channel);
            const int fd = static_cast<int>(reinterpret_cast<std::intptr_t>(BIO_get_data(channel)));
            const auto result = send(fd, data, static_cast<std::size_t>(size), MSG_NOSIGNAL);
            if (result < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) BIO_set_retry_write(channel);
            return static_cast<int>(result);
        }) && BIO_meth_set_read(bio, [](BIO* channel, char* data, int size) {
            BIO_clear_retry_flags(channel);
            const int fd = static_cast<int>(reinterpret_cast<std::intptr_t>(BIO_get_data(channel)));
            const auto result = recv(fd, data, static_cast<std::size_t>(size), 0);
            if (result < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) BIO_set_retry_read(channel);
            return static_cast<int>(result);
        }) && BIO_meth_set_ctrl(bio, [](BIO*, int command, long, void*) -> long { return command == BIO_CTRL_FLUSH; }))
            return bio;
        BIO_meth_free(bio);
        return static_cast<BIO_METHOD*>(nullptr);
    }(), BIO_meth_free);
    return method.get();
}
#endif

class RemoteChannel {
public:
    RemoteChannel() = default;
    ~RemoteChannel() { reset(); }
    RemoteChannel(const RemoteChannel&) = delete;
    RemoteChannel& operator=(const RemoteChannel&) = delete;

    bool attach(TlsSocket socket, SSL_CTX* context, bool server, const char* expectedName = nullptr) {
        reset();
        socket_ = socket;
        ssl_.reset(SSL_new(context));
        if (!ssl_) return false;
#ifdef _WIN32
        if (SSL_set_fd(ssl_.get(), static_cast<int>(socket)) != 1) return false;
#else
        auto* method = linuxSocketBio();
        auto* bio = method ? BIO_new(method) : nullptr;
        if (!bio) return false;
        BIO_set_data(bio, reinterpret_cast<void*>(static_cast<std::intptr_t>(socket)));
        BIO_set_init(bio, 1);
        SSL_set_bio(ssl_.get(), bio, bio);
#endif
        if (server) SSL_set_accept_state(ssl_.get());
        else {
            if (!expectedName || !*expectedName || SSL_set1_host(ssl_.get(), expectedName) != 1 ||
                SSL_set_tlsext_host_name(ssl_.get(), expectedName) != 1) return false;
            SSL_set_hostflags(ssl_.get(), X509_CHECK_FLAG_NO_WILDCARDS | X509_CHECK_FLAG_NEVER_CHECK_SUBJECT);
            SSL_set_connect_state(ssl_.get());
        }
        return true;
    }

    void reset() {
        ssl_.reset();
        if (socket_ != invalidTlsSocket) closeTlsSocket(socket_);
        socket_ = invalidTlsSocket;
        received_ = 0;
    }

    ReadStatus handshake() {
        ERR_clear_error();
        const auto code = SSL_do_handshake(ssl_.get());
        if (code != 1) return classify(code);
        return SSL_get_verify_result(ssl_.get()) == X509_V_OK && SSL_get0_peer_certificate(ssl_.get()) ?
            ReadStatus::Ready : ReadStatus::Failed;
    }

    bool write(Bytes message) {
        if (message.empty() || message.size() > pipeBuffer - 2) return false;
        std::array<std::uint8_t, pipeBuffer> framed;
        framed[0] = static_cast<std::uint8_t>(message.size() >> 8);
        framed[1] = static_cast<std::uint8_t>(message.size());
        std::copy(message.begin(), message.end(), framed.begin() + 2);
        ERR_clear_error();
        // A blocked write closes the peer. This bounds per-peer buffering.
        return SSL_write(ssl_.get(), framed.data(), static_cast<int>(message.size() + 2)) ==
            static_cast<int>(message.size() + 2);
    }

    ReadStatus read(std::span<std::uint8_t> output, std::size_t& size) {
        if (received_ < 2) {
            const auto status = readUntil(2);
            if (status != ReadStatus::Ready) return status;
        }
        size = (static_cast<unsigned>(incoming_[0]) << 8) | incoming_[1];
        if (!size || size > output.size() || size > incoming_.size() - 2) return ReadStatus::Failed;
        const auto status = readUntil(size + 2);
        if (status == ReadStatus::Ready) {
            std::copy_n(incoming_.data() + 2, size, output.data());
            received_ = 0;
        }
        return status;
    }

#ifndef _WIN32
    bool alive() const {
        char byte;
        const auto result = recv(socket_, &byte, 1, MSG_PEEK | MSG_DONTWAIT);
        return result > 0 || (result < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR));
    }
#endif
private:
    ReadStatus classify(int result) const {
        const auto error = SSL_get_error(ssl_.get(), result);
        return error == SSL_ERROR_WANT_READ || error == SSL_ERROR_WANT_WRITE ? ReadStatus::Pending : ReadStatus::Failed;
    }

    ReadStatus readUntil(std::size_t target) {
        while (received_ < target) {
            ERR_clear_error();
            const auto result = SSL_read(ssl_.get(), incoming_.data() + received_, static_cast<int>(target - received_));
            if (result <= 0) return classify(result);
            received_ += static_cast<std::size_t>(result);
        }
        return ReadStatus::Ready;
    }

    TlsSocket socket_{invalidTlsSocket};
    std::unique_ptr<SSL, decltype(&SSL_free)> ssl_{nullptr, SSL_free};
    std::array<std::uint8_t, pipeBuffer> incoming_{};
    std::size_t received_{};
};
}
