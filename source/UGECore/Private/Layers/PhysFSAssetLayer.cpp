#include <Layers/PhysFSAssetLayer.h>
#include <ServiceLocator.h>
#include <UGEApplication.h>
#include <filesystem>
#include <fstream>
#include <format>
#include <algorithm>
#include <limits>

// ---------------------------------------------------------------------------
// Factory
// ---------------------------------------------------------------------------

std::expected<std::unique_ptr<PhysFSAssetLayer>, std::string> PhysFSAssetLayer::Create()
{
    auto layer = std::unique_ptr<PhysFSAssetLayer>(new PhysFSAssetLayer());
    if (auto result = layer->initialize(); !result)
        return std::unexpected(result.error());
    return layer;
}

std::expected<void, std::string> PhysFSAssetLayer::initialize()
{
    if (m_initialized || PHYSFS_isInit())
        return std::unexpected("PhysFSAssetLayer: a PhysicsFS instance is already active");
    if (!PHYSFS_init(UGEApplication::Settings.ExecutablePath))
        return std::unexpected(std::format("PhysFSAssetLayer: init failed: {}", lastError()));
    m_initialized = true;
    auto fail = [this](std::string error) -> std::expected<void, std::string> {
        shutdown();
        return std::unexpected(std::move(error));
    };
    if (auto result = registerAdditionalArchivers(); !result)
        return fail(result.error());

    for (const auto& mount : UGEApplication::Settings.MountPoints)
    {
        std::filesystem::path realPath(mount.RealPath);
        if (realPath.is_relative())
        {
            const char* basePath = SDL_GetBasePath();
            if (!basePath) return fail("PhysFSAssetLayer: cannot locate executable directory");
            realPath = std::filesystem::path(basePath) / realPath;
        }
        std::error_code error;
        const bool EXISTS = std::filesystem::exists(realPath, error);
        if (error) return fail("PhysFSAssetLayer: cannot inspect mount: " + error.message());
        if (!EXISTS)
        {
            Log(std::format("PhysFSAssetLayer: skipping missing mount '{}'", realPath.string()));
            continue;
        }
        if (!Mount(realPath.string().c_str(), mount.VirtualPath.c_str(), mount.Prepend))
            return fail(std::format("PhysFSAssetLayer: failed to mount '{}'", realPath.string()));
        Log(std::format("PhysFSAssetLayer: mounted '{}' -> '{}' (prepend={})",
                        realPath.string(), mount.VirtualPath, mount.Prepend));
    }
    return {};
}

PhysFSAssetLayer::~PhysFSAssetLayer()
{
    shutdown();
}

void PhysFSAssetLayer::shutdown()
{
    if (!m_initialized) return;
    if (!PHYSFS_deinit())
    {
        Log(std::format("PhysFSAssetLayer: shutdown failed: {}", lastError()));
        return;
    }
    m_initialized = false;
    m_archiverLifetimes.clear();
}

std::expected<void, std::string>
PhysFSAssetLayer::registerArchiver(const PHYSFS_Archiver& archiver, std::shared_ptr<void> lifetime)
{
    if (!m_initialized) return std::unexpected("PhysFSAssetLayer: register handlers after initialization");
    // Retain first, so an allocation failure cannot leave registered dangling state.
    m_archiverLifetimes.push_back(std::move(lifetime));
    if (!PHYSFS_registerArchiver(&archiver))
    {
        m_archiverLifetimes.pop_back();
        return std::unexpected(std::format("PhysFSAssetLayer: archiver registration failed: {}", lastError()));
    }
    return {};
}

void PhysFSAssetLayer::SetArchiveError(PHYSFS_ErrorCode code)
{
    PHYSFS_setErrorCode(code);
}

// ---------------------------------------------------------------------------
// Mounting
// ---------------------------------------------------------------------------

bool PhysFSAssetLayer::Mount(const char* RealPath, const char* VirtualPath, bool Prepend)
{
    if (!PHYSFS_mount(RealPath, VirtualPath, Prepend ? 0 : 1))
    {
        Log(std::format("PhysFSAssetLayer: mount('{}' -> '{}') failed: {}", RealPath, VirtualPath, lastError()));
        return false;
    }
    return true;
}

bool PhysFSAssetLayer::Unmount(const char* RealPath)
{
    if (!PHYSFS_unmount(RealPath))
    {
        Log(std::format("PhysFSAssetLayer: unmount('{}') failed: {}", RealPath, lastError()));
        return false;
    }
    return true;
}

// ---------------------------------------------------------------------------
// Reading
// ---------------------------------------------------------------------------

SDL_IOStream* PhysFSAssetLayer::OpenAsIOStream(const char* VirtualPath) const
{
    PHYSFS_File* File = PHYSFS_openRead(VirtualPath);
    if (!File)
    {
        Log(std::format("PhysFSAssetLayer: openRead('{}') failed: {}", VirtualPath, lastError()));
        return nullptr;
    }

    const PHYSFS_sint64 LENGTH = PHYSFS_fileLength(File);
    if (LENGTH < 0 || static_cast<PHYSFS_uint64>(LENGTH) > std::numeric_limits<size_t>::max())
    {
        PHYSFS_close(File);
        return nullptr;
    }
    void* buffer = SDL_malloc(std::max<size_t>(1, static_cast<size_t>(LENGTH)));
    if (!buffer) { PHYSFS_close(File); return nullptr; }
    const auto count = PHYSFS_readBytes(File, buffer, static_cast<PHYSFS_uint64>(LENGTH));
    PHYSFS_close(File);
    if (count != LENGTH) { SDL_free(buffer); return nullptr; }
    auto* stream = SDL_IOFromConstMem(buffer, static_cast<size_t>(LENGTH));
    if (!stream) { SDL_free(buffer); return nullptr; }
    if (!SDL_SetPointerProperty(SDL_GetIOProperties(stream), SDL_PROP_IOSTREAM_MEMORY_FREE_FUNC_POINTER,
                                reinterpret_cast<void*>(SDL_free)))
    {
        SDL_CloseIO(stream);
        SDL_free(buffer);
        return nullptr;
    }
    return stream;
}

std::vector<std::byte> PhysFSAssetLayer::ReadFile(const char* VirtualPath) const
{
    PHYSFS_File* File = PHYSFS_openRead(VirtualPath);
    if (!File)
    {
        Log(std::format("PhysFSAssetLayer: readFile('{}') failed: {}", VirtualPath, lastError()));
        return {};
    }

    const PHYSFS_sint64 LENGTH = PHYSFS_fileLength(File);
    if (LENGTH < 0 || static_cast<PHYSFS_uint64>(LENGTH) > std::numeric_limits<size_t>::max())
    {
        PHYSFS_close(File);
        return {};
    }
    std::vector<std::byte> buffer(static_cast<size_t>(LENGTH));
    const auto count = PHYSFS_readBytes(File, buffer.data(), static_cast<PHYSFS_uint64>(LENGTH));
    PHYSFS_close(File);
    if (count != LENGTH)
    {
        Log(std::format("PhysFSAssetLayer: incomplete read of '{}'", VirtualPath));
        return {};
    }
    return buffer;
}

// ---------------------------------------------------------------------------
// Querying
// ---------------------------------------------------------------------------

bool PhysFSAssetLayer::Exists(const char* VirtualPath) const
{
    return PHYSFS_exists(VirtualPath) != 0;
}

std::vector<std::string> PhysFSAssetLayer::ListFiles(const char* VirtualDir) const
{
    std::vector<std::string> Result;
    const std::string directory = std::string(VirtualDir) == "/" ? "" : VirtualDir;
    listFilesRecursive(directory.c_str(), Result);
    return Result;
}

void PhysFSAssetLayer::LogFiles(const char* VirtualDir) const
{
    for (const auto& Path : ListFiles(VirtualDir))
    {
        PHYSFS_Stat Stat{};
        PHYSFS_stat(Path.c_str(), &Stat);
        Log(std::format("Asset: {} ({} bytes)", Path, Stat.filesize));
    }
}

// ---------------------------------------------------------------------------
// DumpAsset
// ---------------------------------------------------------------------------

bool PhysFSAssetLayer::DumpAsset(const char* VirtualPath) const
{
    // ── 1. Validate the path exists in the VFS ────────────────────────────────
    if (!Exists(VirtualPath))
    {
        Log(std::format("DumpAsset: '{}' not found in virtual filesystem.", VirtualPath));
        return false;
    }

    // ── 2. Build destination path: {exeDir}/OVERRIDE/{VirtualPath} ────────────
    // SDL_GetBasePath() uses GetModuleFileNameW internally and is reliable
    // regardless of how the application was launched (Explorer, CLI, IDE).
    // PHYSFS_getBaseDir() derives from argv[0] and can return a bare drive root
    // (e.g. "C:\") when the WIN32 subsystem is active and argv[0] has no path.
    const char* BaseDirCStr = SDL_GetBasePath();
    if (!BaseDirCStr)
    {
        Log("DumpAsset: SDL_GetBasePath() returned null.");
        return false;
    }

    // Strip leading separators from VirtualPath.  std::filesystem::path::operator/
    // treats a right-hand operand that starts with '/' as an absolute path and
    // silently discards everything accumulated on the left — killing both the base
    // directory and the OVERRIDE component.
    const char* RelVPath = VirtualPath;
    while (*RelVPath == '/' || *RelVPath == '\\')
        ++RelVPath;

    const std::filesystem::path DestPath =
        std::filesystem::path(BaseDirCStr) / "OVERRIDE" / RelVPath;

    // ── 3. Same-location guard ────────────────────────────────────────────────
    // PHYSFS_getRealDir returns the archive or directory root that contains the
    // file.  For a directory mount, realDir/VirtualPath IS the real file on disk.
    // For a zip/archive mount the composed path won't exist on disk, so
    // std::filesystem::exists returns false and the guard passes harmlessly.
    if (const char* RealDirCStr = PHYSFS_getRealDir(VirtualPath))
    {
        const std::filesystem::path CandidateSrc =
            std::filesystem::path(RealDirCStr) / RelVPath;

        std::error_code ExistsEc;
        if (std::filesystem::exists(CandidateSrc, ExistsEc))
        {
            std::error_code Ec1, Ec2;
            const auto CanonSrc  = std::filesystem::weakly_canonical(CandidateSrc, Ec1);
            const auto CanonDest = std::filesystem::weakly_canonical(DestPath,     Ec2);
            if (!Ec1 && !Ec2 && CanonSrc == CanonDest)
            {
                Log(std::format(
                    "DumpAsset: '{}' source and destination are the same file ({}), skipping.",
                    VirtualPath, CanonDest.string()));
                return false;
            }
        }
    }

    // ── 4. Read the asset into memory ─────────────────────────────────────────
    PHYSFS_Stat Stat{};
    PHYSFS_stat(VirtualPath, &Stat);
    const auto Bytes = ReadFile(VirtualPath);
    if (Bytes.empty() && Stat.filesize > 0)
        return false;   // ReadFile already logged the error

    // ── 5. Create intermediate directories ────────────────────────────────────
    std::error_code DirEc;
    std::filesystem::create_directories(DestPath.parent_path(), DirEc);
    if (DirEc)
    {
        Log(std::format("DumpAsset: failed to create directories for '{}': {}",
            DestPath.string(), DirEc.message()));
        return false;
    }

    // ── 6. Write to disk ──────────────────────────────────────────────────────
    std::ofstream Out(DestPath, std::ios::binary | std::ios::trunc);
    if (!Out)
    {
        Log(std::format("DumpAsset: failed to open '{}' for writing.", DestPath.string()));
        return false;
    }
    Out.write(reinterpret_cast<const char*>(Bytes.data()),
              static_cast<std::streamsize>(Bytes.size()));
    if (!Out)
    {
        Log(std::format("DumpAsset: write error on '{}'.", DestPath.string()));
        return false;
    }
    Out.close();

    Log(std::format("DumpAsset: '{}' → '{}' ({} bytes)",
        VirtualPath, DestPath.string(), Bytes.size()));
    return true;
}

// ---------------------------------------------------------------------------
// Private helpers
// ---------------------------------------------------------------------------

void PhysFSAssetLayer::listFilesRecursive(const char* Dir, std::vector<std::string>& Out) const
{
    char** Files = PHYSFS_enumerateFiles(Dir);
    if (!Files) return;
    for (char** F = Files; *F != nullptr; ++F)
    {
        std::string FullPath = *Dir ? std::string(Dir) + "/" + *F : std::string(*F);
        // Normalise root-level paths (avoid leading "/")
        if (FullPath.starts_with("//"))
            FullPath = FullPath.substr(1);

        PHYSFS_Stat Stat{};
        if (!PHYSFS_stat(FullPath.c_str(), &Stat)) continue;

        if (Stat.filetype == PHYSFS_FILETYPE_DIRECTORY)
            listFilesRecursive(FullPath.c_str(), Out);
        else
            Out.push_back(FullPath);
    }
    PHYSFS_freeList(Files);
}

const char* PhysFSAssetLayer::lastError()
{
    return PHYSFS_getErrorByCode(PHYSFS_getLastErrorCode());
}
