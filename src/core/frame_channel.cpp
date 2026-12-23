#include "core/frame_channel.h"

#include <sddl.h>

#include <atomic>
#include <cstring>

namespace deskcam {

namespace {
constexpr uint32_t kMagic = 0x314D4344; // "DCM1"
constexpr uint32_t kSlots = 3;
constexpr uint32_t kSlotBytes = Nv12Bytes(kMaxFrame);
}

struct ChannelLayout {
    std::atomic<uint32_t> magic;
    std::atomic<uint32_t> refresh;   // Raised by every new reader.
    std::atomic<uint64_t> wanted;    // width << 32 | height
    std::atomic<uint64_t> readerBeat;
    std::atomic<uint64_t> writerBeat;
    std::atomic<uint64_t> published; // Frame n is in slot n % kSlots. 0 means none.
    std::atomic<uint64_t> slotSize[kSlots];
    alignas(64) uint8_t slots[kSlots][kSlotBytes];
};
static_assert(std::atomic<uint64_t>::is_always_lock_free);

namespace {
uint64_t Pack(Size s) { return uint64_t(s.width) << 32 | s.height; }
Size Unpack(uint64_t v) { return { uint32_t(v >> 32), uint32_t(v) }; }

bool Fresh(uint64_t beat, uint64_t now) { return beat && now <= beat + kStaleMs; }

bool IsSid(const std::wstring& text)
{
    PSID sid = nullptr;
    if (!ConvertStringSidToSidW(text.c_str(), &sid)) return false;
    LocalFree(sid);
    return text.starts_with(L"S-1-");
}
}

bool IsUsableFrameSize(Size s)
{
    return s.width >= 2 && s.height >= 2 && s.width % 2 == 0 && s.height % 2 == 0
        && s.width <= kMaxFrame.width && s.height <= kMaxFrame.height;
}

// ChannelMemory

ChannelMemory::~ChannelMemory()
{
    if (view_) UnmapViewOfFile(view_);
    if (section_) CloseHandle(section_);
}

ChannelMemory ChannelMemory::Map(HANDLE section)
{
    ChannelMemory m;
    if (!section) return m;
    m.section_ = section;
    m.view_ = static_cast<ChannelLayout*>(
        MapViewOfFile(section, FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, sizeof(ChannelLayout)));
    return m;
}

ChannelMemory ChannelMemory::Create(const std::wstring& userSid)
{
    // Full access for SYSTEM, LOCAL SERVICE and the creator; the one user may read and
    // write; medium integrity, so the app can write to memory a service made.
    const std::wstring sddl = L"D:P(A;;GA;;;SY)(A;;GA;;;LS)(A;;GA;;;OW)(A;;GRGW;;;" + userSid + L")S:(ML;;NW;;;ME)";
    SECURITY_ATTRIBUTES sa{ sizeof(sa) };
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(
            sddl.c_str(), SDDL_REVISION_1, &sa.lpSecurityDescriptor, nullptr))
        return {};

    ChannelMemory m;
    // Without the service privilege (in tests) only the session's own namespace is open.
    for (auto prefix : { L"Global\\DeskCam-", L"Local\\DeskCam-" }) {
        const auto name = prefix + userSid;
        HANDLE section = CreateFileMappingW(
            INVALID_HANDLE_VALUE, &sa, PAGE_READWRITE, 0, sizeof(ChannelLayout), name.c_str());
        if (!section) section = OpenFileMappingW(FILE_MAP_READ | FILE_MAP_WRITE, FALSE, name.c_str());
        m = Map(section);
        if (m) break;
    }
    LocalFree(sa.lpSecurityDescriptor);
    return m;
}

ChannelMemory ChannelMemory::Open(const std::wstring& userSid)
{
    for (auto prefix : { L"Global\\DeskCam-", L"Local\\DeskCam-" }) {
        auto m = Map(OpenFileMappingW(FILE_MAP_READ | FILE_MAP_WRITE, FALSE, (prefix + userSid).c_str()));
        if (m) return m;
    }
    return {};
}

// FrameReader

std::unique_ptr<FrameReader> FrameReader::Create(const std::wstring& userSid, Size size)
{
    if (!IsSid(userSid) || !IsUsableFrameSize(size)) return nullptr;
    auto memory = ChannelMemory::Create(userSid);
    if (!memory) return nullptr;

    auto r = std::make_unique<FrameReader>();
    r->size_ = size;
    r->first_ = memory->published.load();
    memory->wanted = Pack(size);
    memory->readerBeat = GetTickCount64();
    memory->refresh.fetch_add(1);
    memory->magic = kMagic;
    r->memory_ = std::move(memory);
    return r;
}

bool FrameReader::Read(uint8_t* nv12, uint64_t now)
{
    memory_->readerBeat = now;
    if (!Fresh(memory_->writerBeat, now)) return false;

    // The writer fills the slot after the newest one, so a copy is whole if at most one
    // frame was published meanwhile: the slot being filled is then still another one.
    for (int attempt = 0; attempt < 5; ++attempt) {
        const uint64_t n = memory_->published.load(std::memory_order_acquire);
        if (n == first_ || n == 0) return false;
        const uint32_t slot = n % kSlots;
        if (Unpack(memory_->slotSize[slot]) != size_) return false;
        memcpy(nv12, memory_->slots[slot], Nv12Bytes(size_));
        std::atomic_thread_fence(std::memory_order_acquire);
        if (memory_->published.load(std::memory_order_relaxed) - n <= 1) return true;
    }
    return false;
}

// FrameWriter

std::unique_ptr<FrameWriter> FrameWriter::Open(const std::wstring& userSid)
{
    auto memory = ChannelMemory::Open(userSid);
    if (!memory || memory->magic != kMagic) return nullptr;
    auto w = std::make_unique<FrameWriter>();
    w->memory_ = std::move(memory);
    return w;
}

std::optional<Size> FrameWriter::Wanted() const
{
    const Size s = Unpack(memory_->wanted);
    if (!IsUsableFrameSize(s)) return std::nullopt;
    return s;
}

bool FrameWriter::ReaderAlive(uint64_t now) const { return Fresh(memory_->readerBeat, now); }

bool FrameWriter::TakeRefresh()
{
    const uint32_t r = memory_->refresh;
    if (r == refreshSeen_) return false;
    refreshSeen_ = r;
    return true;
}

void FrameWriter::Publish(Size size, const uint8_t* y, uint32_t yPitch, const uint8_t* uv, uint32_t uvPitch)
{
    if (!IsUsableFrameSize(size)) return;
    const uint64_t n = memory_->published.load(std::memory_order_relaxed) + 1;
    const uint32_t slot = n % kSlots;
    uint8_t* out = memory_->slots[slot];
    memory_->slotSize[slot] = Pack(size);
    for (uint32_t row = 0; row < size.height; ++row, out += size.width)
        memcpy(out, y + size_t(row) * yPitch, size.width);
    for (uint32_t row = 0; row < size.height / 2; ++row, out += size.width)
        memcpy(out, uv + size_t(row) * uvPitch, size.width);
    memory_->published.store(n, std::memory_order_release);
    Beat();
}

void FrameWriter::Beat(uint64_t now) { memory_->writerBeat = now; }

}
