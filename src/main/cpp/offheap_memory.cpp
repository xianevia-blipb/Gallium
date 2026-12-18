#include <jni.h>
#include <cstdint>
#include <cstring>
#include <vector>
#include <mutex>
#include <new>

#if !defined(_GLIBCXX_HAS_GTHREADS) && defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

static_assert(sizeof(jlong) == 8, "jlong must be 64-bit for handle encoding");

namespace {

constexpr jsize NIBBLE_ARRAY_BYTES = 2048;
constexpr int32_t BUCKET_EMPTY = -1;
constexpr int32_t BUCKET_TOMBSTONE = -2;

#ifdef _GLIBCXX_HAS_GTHREADS
using NativeMutex = std::mutex;
using NativeLock = std::lock_guard<std::mutex>;
#elif defined(_WIN32)
class NativeMutex {
public:
    NativeMutex() noexcept {
        InitializeCriticalSectionAndSpinCount(&cs_, 4000);
    }
    ~NativeMutex() noexcept {
        DeleteCriticalSection(&cs_);
    }
    NativeMutex(const NativeMutex&) = delete;
    NativeMutex& operator=(const NativeMutex&) = delete;

    void lock() noexcept {
        EnterCriticalSection(&cs_);
    }
    void unlock() noexcept {
        LeaveCriticalSection(&cs_);
    }

private:
    CRITICAL_SECTION cs_;
};

class NativeLock {
public:
    explicit NativeLock(NativeMutex& mutex) noexcept : mutex_(mutex) {
        mutex_.lock();
    }
    ~NativeLock() noexcept {
        mutex_.unlock();
    }
    NativeLock(const NativeLock&) = delete;
    NativeLock& operator=(const NativeLock&) = delete;

private:
    NativeMutex& mutex_;
};
#else
#error "No threading primitive available"
#endif

struct BufferEntry {
    uint8_t* data = nullptr;
    uint64_t hash = 0;
    uint32_t ref_count = 0;
    uint32_t generation = 1;
    int32_t next_free = -1;
};

NativeMutex g_mutex;
std::vector<BufferEntry> g_entries;
std::vector<int32_t> g_buckets;
int32_t g_free_head = -1;
size_t g_active_count = 0;
size_t g_tombstones = 0;

uint64_t fnv1a_64(const uint8_t* data, size_t len) noexcept {
    uint64_t hash = 14695981039346656037ULL;
    for (size_t i = 0; i < len; ++i) {
        hash ^= static_cast<uint64_t>(data[i]);
        hash *= 1099511628211ULL;
    }
    return hash;
}

jlong encode_handle(uint32_t index, uint32_t generation) noexcept {
    const uint64_t raw = (static_cast<uint64_t>(generation) << 32) |
                         static_cast<uint64_t>(index + 1U);
    return static_cast<jlong>(raw);
}

bool decode_handle(jlong handle, uint32_t& out_index, uint32_t& out_generation) noexcept {
    const uint64_t raw = static_cast<uint64_t>(handle);
    const uint32_t slot_one_based = static_cast<uint32_t>(raw & 0xFFFFFFFFULL);
    if (slot_one_based == 0U) {
        return false;
    }
    const uint32_t index = slot_one_based - 1U;
    if (index >= g_entries.size()) {
        return false;
    }
    out_index = index;
    out_generation = static_cast<uint32_t>(raw >> 32);
    return true;
}

void rehash_table(size_t new_capacity) {
    std::vector<int32_t> new_buckets(new_capacity, BUCKET_EMPTY);
    const size_t mask = new_capacity - 1;

    for (size_t i = 0; i < g_entries.size(); ++i) {
        const BufferEntry& entry = g_entries[i];
        if (entry.data == nullptr || entry.ref_count == 0U) {
            continue;
        }
        size_t pos = static_cast<size_t>(entry.hash) & mask;
        while (new_buckets[pos] != BUCKET_EMPTY) {
            pos = (pos + 1) & mask;
        }
        new_buckets[pos] = static_cast<int32_t>(i);
    }

    g_buckets.swap(new_buckets);
    g_tombstones = 0;
}

void ensure_capacity_for_insert() {
    if (g_buckets.empty()) {
        rehash_table(256);
        return;
    }
    const size_t used = g_active_count + g_tombstones + 1;
    if (used * 10 >= g_buckets.size() * 6) {
        size_t next_cap = g_buckets.size();
        if (g_active_count * 2 >= g_buckets.size()) {
            next_cap *= 2;
        }
        rehash_table(next_cap);
    }
}

void erase_from_buckets(uint32_t entry_index, uint64_t hash) noexcept {
    if (g_buckets.empty()) {
        return;
    }
    const size_t mask = g_buckets.size() - 1;
    size_t pos = static_cast<size_t>(hash) & mask;
    for (size_t step = 0; step < g_buckets.size(); ++step) {
        const int32_t bucket = g_buckets[pos];
        if (bucket == BUCKET_EMPTY) {
            return;
        }
        if (bucket == static_cast<int32_t>(entry_index)) {
            g_buckets[pos] = BUCKET_TOMBSTONE;
            ++g_tombstones;
            return;
        }
        pos = (pos + 1) & mask;
    }
}

void release_locked(jlong handle) noexcept {
    uint32_t idx = 0;
    uint32_t gen = 0;
    if (!decode_handle(handle, idx, gen)) {
        return;
    }

    BufferEntry& entry = g_entries[idx];
    if (entry.generation != gen || entry.ref_count == 0U || entry.data == nullptr) {
        return;
    }

    --entry.ref_count;
    if (entry.ref_count == 0U) {
        erase_from_buckets(idx, entry.hash);
        delete[] entry.data;
        entry.data = nullptr;
        entry.hash = 0;
        ++entry.generation;
        entry.next_free = g_free_head;
        g_free_head = static_cast<int32_t>(idx);
        if (g_active_count > 0) {
            --g_active_count;
        }
    }
}

} // namespace

extern "C" {

JNIEXPORT jlong JNICALL Java_com_tinyheap_NativeBridge_nativeIntern(
        JNIEnv* env, jclass /*clazz*/, jbyteArray bytes) {
    if (env == nullptr || bytes == nullptr) {
        return 0;
    }
    if (env->GetArrayLength(bytes) != NIBBLE_ARRAY_BYTES) {
        return 0;
    }

    uint8_t local_buf[NIBBLE_ARRAY_BYTES];
    env->GetByteArrayRegion(bytes, 0, NIBBLE_ARRAY_BYTES, reinterpret_cast<jbyte*>(local_buf));
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return 0;
    }

    const uint64_t hash = fnv1a_64(local_buf, NIBBLE_ARRAY_BYTES);

    NativeLock lock(g_mutex);
    ensure_capacity_for_insert();

    const size_t mask = g_buckets.size() - 1;
    size_t pos = static_cast<size_t>(hash) & mask;
    size_t first_tombstone = g_buckets.size();

    for (size_t step = 0; step < g_buckets.size(); ++step) {
        const int32_t bucket = g_buckets[pos];
        if (bucket == BUCKET_EMPTY) {
            break;
        }
        if (bucket == BUCKET_TOMBSTONE) {
            if (first_tombstone == g_buckets.size()) {
                first_tombstone = pos;
            }
        } else {
            BufferEntry& existing = g_entries[static_cast<size_t>(bucket)];
            if (existing.hash == hash &&
                existing.data != nullptr &&
                existing.ref_count < UINT32_MAX &&
                std::memcmp(existing.data, local_buf, NIBBLE_ARRAY_BYTES) == 0) {
                ++existing.ref_count;
                return encode_handle(static_cast<uint32_t>(bucket), existing.generation);
            }
        }
        pos = (pos + 1) & mask;
    }

    uint8_t* allocated = new (std::nothrow) uint8_t[NIBBLE_ARRAY_BYTES];
    if (allocated == nullptr) {
        return 0;
    }
    std::memcpy(allocated, local_buf, NIBBLE_ARRAY_BYTES);

    uint32_t new_index = 0;
    if (g_free_head >= 0) {
        new_index = static_cast<uint32_t>(g_free_head);
        g_free_head = g_entries[new_index].next_free;
    } else {
        new_index = static_cast<uint32_t>(g_entries.size());
        g_entries.push_back(BufferEntry{});
    }

    BufferEntry& entry = g_entries[new_index];
    entry.data = allocated;
    entry.hash = hash;
    entry.ref_count = 1;
    entry.next_free = -1;

    const size_t insert_pos = (first_tombstone < g_buckets.size()) ? first_tombstone : pos;
    if (g_buckets[insert_pos] == BUCKET_TOMBSTONE && g_tombstones > 0) {
        --g_tombstones;
    }
    g_buckets[insert_pos] = static_cast<int32_t>(new_index);
    ++g_active_count;

    return encode_handle(new_index, entry.generation);
}

JNIEXPORT jboolean JNICALL Java_com_tinyheap_NativeBridge_nativeReadAndRelease(
        JNIEnv* env, jclass /*clazz*/, jlong handle, jbyteArray dest) {
    if (env == nullptr || dest == nullptr || handle == 0) {
        return JNI_FALSE;
    }
    if (env->GetArrayLength(dest) != NIBBLE_ARRAY_BYTES) {
        return JNI_FALSE;
    }

    uint8_t local_buf[NIBBLE_ARRAY_BYTES];
    {
        NativeLock lock(g_mutex);
        uint32_t idx = 0;
        uint32_t gen = 0;
        if (!decode_handle(handle, idx, gen)) {
            return JNI_FALSE;
        }
        const BufferEntry& entry = g_entries[idx];
        if (entry.generation != gen || entry.ref_count == 0U || entry.data == nullptr) {
            return JNI_FALSE;
        }
        std::memcpy(local_buf, entry.data, NIBBLE_ARRAY_BYTES);
        release_locked(handle);
    }

    env->SetByteArrayRegion(dest, 0, NIBBLE_ARRAY_BYTES, reinterpret_cast<const jbyte*>(local_buf));
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return JNI_FALSE;
    }
    return JNI_TRUE;
}

JNIEXPORT void JNICALL Java_com_tinyheap_NativeBridge_nativeRelease(
        JNIEnv* /*env*/, jclass /*clazz*/, jlong handle) {
    if (handle == 0) {
        return;
    }
    NativeLock lock(g_mutex);
    release_locked(handle);
}

} // extern "C"