#include <Layers/PhysFSAssetLayer.h>
#include <cstring>
#include <new>

// Minimal read-only fixture format: "UGE1" followed by the contents of custom.txt.
// The underlying PHYSFS_Io belongs to the archive; each file owns a duplicate.
namespace
{
struct FileState { PHYSFS_Io* source; };
std::weak_ptr<int> handlerContext;
bool invalidContextLifetime = false;

PHYSFS_sint64 PHYSFS_CALL readFile(PHYSFS_Io* io, void* buffer, PHYSFS_uint64 size)
{
    auto* source = static_cast<FileState*>(io->opaque)->source;
    return source->read(source, buffer, size);
}
int PHYSFS_CALL seekFile(PHYSFS_Io* io, PHYSFS_uint64 offset)
{
    auto* source = static_cast<FileState*>(io->opaque)->source;
    const auto length = source->length(source);
    if (length < 4 || offset > static_cast<PHYSFS_uint64>(length - 4))
    {
        PhysFSAssetLayer::SetArchiveError(PHYSFS_ERR_PAST_EOF);
        return 0;
    }
    return source->seek(source, offset + 4);
}
PHYSFS_sint64 PHYSFS_CALL tellFile(PHYSFS_Io* io)
{
    auto* source = static_cast<FileState*>(io->opaque)->source;
    return source->tell(source) - 4;
}
PHYSFS_sint64 PHYSFS_CALL lengthFile(PHYSFS_Io* io)
{
    auto* source = static_cast<FileState*>(io->opaque)->source;
    return source->length(source) - 4;
}
void PHYSFS_CALL destroyFile(PHYSFS_Io* io)
{
    auto* state = static_cast<FileState*>(io->opaque);
    state->source->destroy(state->source);
    delete state;
    delete io;
}
PHYSFS_Io* createFile(PHYSFS_Io* source);
PHYSFS_Io* PHYSFS_CALL duplicateFile(PHYSFS_Io* io)
{
    return createFile(static_cast<FileState*>(io->opaque)->source);
}
PHYSFS_Io* createFile(PHYSFS_Io* source)
{
    auto* copy = source->duplicate(source);
    if (!copy) return nullptr;
    auto* state = new (std::nothrow) FileState{copy};
    auto* io = new (std::nothrow) PHYSFS_Io{};
    if (!state || !io || !copy->seek(copy, 4))
    {
        delete state;
        delete io;
        copy->destroy(copy);
        PhysFSAssetLayer::SetArchiveError(PHYSFS_ERR_OUT_OF_MEMORY);
        return nullptr;
    }
    io->opaque = state;
    io->read = readFile;
    io->seek = seekFile;
    io->tell = tellFile;
    io->length = lengthFile;
    io->duplicate = duplicateFile;
    io->destroy = destroyFile;
    return io;
}
void* PHYSFS_CALL openArchive(PHYSFS_Io* io, const char*, int forWrite, int* claimed)
{
    char magic[4];
    if (!io || !io->seek(io, 0) || io->read(io, magic, 4) != 4 || std::memcmp(magic, "UGE1", 4))
        return nullptr;
    *claimed = 1;
    if (forWrite)
    {
        PhysFSAssetLayer::SetArchiveError(PHYSFS_ERR_READ_ONLY);
        return nullptr;
    }
    return io;
}
PHYSFS_EnumerateCallbackResult PHYSFS_CALL enumerate(void*, const char* dir,
    PHYSFS_EnumerateCallback callback, const char* original, void* data)
{
    if (*dir) return PHYSFS_ENUM_OK;
    const auto result = callback(data, original, "custom.txt");
    if (result == PHYSFS_ENUM_ERROR) PhysFSAssetLayer::SetArchiveError(PHYSFS_ERR_APP_CALLBACK);
    return result;
}
PHYSFS_Io* PHYSFS_CALL openRead(void* archive, const char* name)
{
    if (std::strcmp(name, "custom.txt"))
    {
        PhysFSAssetLayer::SetArchiveError(PHYSFS_ERR_NOT_FOUND);
        return nullptr;
    }
    return createFile(static_cast<PHYSFS_Io*>(archive));
}
PHYSFS_Io* PHYSFS_CALL rejectWrite(void*, const char*)
{
    PhysFSAssetLayer::SetArchiveError(PHYSFS_ERR_READ_ONLY);
    return nullptr;
}
int PHYSFS_CALL rejectMutation(void*, const char*)
{
    PhysFSAssetLayer::SetArchiveError(PHYSFS_ERR_READ_ONLY);
    return 0;
}
int PHYSFS_CALL statFile(void* archive, const char* name, PHYSFS_Stat* stat)
{
    if (*name && std::strcmp(name, "custom.txt"))
    {
        PhysFSAssetLayer::SetArchiveError(PHYSFS_ERR_NOT_FOUND);
        return 0;
    }
    *stat = {};
    auto* io = static_cast<PHYSFS_Io*>(archive);
    stat->filesize = *name ? io->length(io) - 4 : 0;
    stat->filetype = *name ? PHYSFS_FILETYPE_REGULAR : PHYSFS_FILETYPE_DIRECTORY;
    stat->readonly = 1;
    stat->modtime = stat->createtime = stat->accesstime = -1;
    return 1;
}
void PHYSFS_CALL closeArchive(void* archive)
{
    if (handlerContext.expired()) invalidContextLifetime = true;
    auto* io = static_cast<PHYSFS_Io*>(archive);
    io->destroy(io);
}
PHYSFS_Archiver makeArchiver(const char* extension)
{
    return {0, {extension, "UGE test archive", "UGE", "", 0}, openArchive, enumerate,
            openRead, rejectWrite, rejectWrite, rejectMutation, rejectMutation, statFile, closeArchive};
}
}

class TestGameAssets : public PhysFSAssetLayer
{
public:
    REGISTER_LAYER_OVERRIDE("test-game-assets", AssetLayer, TestGameAssets)
    SDL_IOStream* OpenAsIOStream(const char* path) const override
    {
        // This resource exists only through the interface, not in PhysicsFS.
        if (std::strcmp(path, "assets/virtual.txt") == 0)
            return SDL_IOFromConstMem("plugin stream", 13);
        return PhysFSAssetLayer::OpenAsIOStream(path);
    }
    static std::expected<std::unique_ptr<TestGameAssets>, std::string> Create()
    {
        auto layer = std::unique_ptr<TestGameAssets>(new TestGameAssets());
        if (auto result = layer->initialize(); !result) return std::unexpected(result.error());
        return layer;
    }
protected:
    std::expected<void, std::string> registerAdditionalArchivers() override
    {
        if (invalidContextLifetime) return std::unexpected("callback context died before archive closure");
        auto context = std::make_shared<int>(42);
        handlerContext = context;
        return registerArchiver(makeArchiver("UGEARCHIVE"), std::move(context));
    }
private:
    TestGameAssets() = default;
};

class ConflictingGameAssets : public PhysFSAssetLayer
{
public:
    REGISTER_LAYER_OVERRIDE("test-conflicting-assets", AssetLayer, ConflictingGameAssets)
    static std::expected<std::unique_ptr<ConflictingGameAssets>, std::string> Create()
    {
        auto layer = std::unique_ptr<ConflictingGameAssets>(new ConflictingGameAssets());
        if (auto result = layer->initialize(); !result) return std::unexpected(result.error());
        return layer;
    }
protected:
    std::expected<void, std::string> registerAdditionalArchivers() override
    {
        auto result = registerArchiver(makeArchiver("UGEARCHIVE"));
        if (!result) return result;
        return registerArchiver(makeArchiver("UGEARCHIVE"));
    }
private:
    ConflictingGameAssets() = default;
};
