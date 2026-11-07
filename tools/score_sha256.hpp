#pragma once
#include <algorithm>
#include <array>
#include <cstring>
#include <stdexcept>
#include <string>
#include <string_view>
#ifdef SCORE_WINDOWS_SHA256
#define NOMINMAX
#include <windows.h>
#include <bcrypt.h>
#elif defined(SCORE_LINUX_SHA256)
#include <cerrno>
#include <linux/if_alg.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

class ScoreSha256 {
#ifdef SCORE_WINDOWS_SHA256
    BCRYPT_ALG_HANDLE alg_ = nullptr;
    BCRYPT_HASH_HANDLE hash_ = nullptr;
#elif defined(SCORE_LINUX_SHA256)
    int hash_ = -1;
#endif
public:
    explicit ScoreSha256(bool hash = true) {
#ifdef SCORE_WINDOWS_SHA256
        if (hash && (BCryptOpenAlgorithmProvider(&alg_, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0 ||
                     BCryptCreateHash(alg_, &hash_, nullptr, 0, nullptr, 0, 0) < 0))
            throw std::runtime_error("cannot initialize SHA-256");
#elif defined(SCORE_LINUX_SHA256)
        if (hash) {
            sockaddr_alg addr{};
            addr.salg_family = AF_ALG;
            std::memcpy(addr.salg_type, "hash", 5);
            std::memcpy(addr.salg_name, "sha256", 7);
            int algorithm = socket(AF_ALG, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
            if (algorithm >= 0) {
                if (bind(algorithm, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) == 0)
                    hash_ = accept4(algorithm, nullptr, nullptr, SOCK_CLOEXEC);
                close(algorithm);
            }
            if (hash_ < 0) throw std::runtime_error("cannot initialize Linux SHA-256");
        }
#endif
    }
    ~ScoreSha256() {
#ifdef SCORE_WINDOWS_SHA256
        if (hash_) BCryptDestroyHash(hash_);
        if (alg_) BCryptCloseAlgorithmProvider(alg_, 0);
#elif defined(SCORE_LINUX_SHA256)
        if (hash_ >= 0) close(hash_);
#endif
    }
    ScoreSha256(const ScoreSha256&) = delete;
    ScoreSha256& operator=(const ScoreSha256&) = delete;
    void update(std::string_view data) {
#ifdef SCORE_WINDOWS_SHA256
        while (hash_ && !data.empty()) {
            const auto length = static_cast<ULONG>(std::min<size_t>(data.size(), 32 << 20));
            if (BCryptHashData(hash_, reinterpret_cast<PUCHAR>(const_cast<char*>(data.data())), length, 0) < 0)
                throw std::runtime_error("cannot hash score data");
            data.remove_prefix(length);
        }
#elif defined(SCORE_LINUX_SHA256)
        if (hash_ >= 0) {
            size_t done = 0;
            while (done < data.size()) {
                ssize_t n = send(hash_, data.data() + done, data.size() - done, MSG_MORE | MSG_NOSIGNAL);
                if (n < 0 && errno == EINTR) continue;
                if (n <= 0) throw std::runtime_error("cannot hash prediction");
                done += static_cast<size_t>(n);
            }
        }
#endif
    }
#if defined(SCORE_WINDOWS_SHA256) || defined(SCORE_LINUX_SHA256)
    std::string digest() {
        std::array<unsigned char,32> sum;
#ifdef SCORE_WINDOWS_SHA256
        if (BCryptFinishHash(hash_, sum.data(), sum.size(), 0) < 0)
#else
        if (send(hash_, nullptr, 0, MSG_NOSIGNAL) < 0 ||
            recv(hash_, sum.data(), sum.size(), MSG_WAITALL) != static_cast<ssize_t>(sum.size()))
#endif
            throw std::runtime_error("cannot finalize prediction hash");
        std::string text;
        for (auto b : sum) {
            constexpr char hex[] = "0123456789abcdef";
            text += hex[b >> 4];
            text += hex[b & 15];
        }
        return text;
    }
#endif
};
