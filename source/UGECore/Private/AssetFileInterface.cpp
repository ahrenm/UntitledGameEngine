#include <AssetFileInterface.h>
#include <Layers/AssetLayer.h>
#include <ServiceLocator.h>
#include <SDL3/SDL.h>
#include <cstdio>
#include <limits>

Rml::FileHandle AssetFileInterface::Open(const Rml::String& path)
{
    auto* assets = ServiceLocator::TryGet<AssetLayer>();
    return reinterpret_cast<Rml::FileHandle>(assets ? assets->OpenAsIOStream(path.c_str()) : nullptr);
}

void AssetFileInterface::Close(Rml::FileHandle file)
{
    if (file) SDL_CloseIO(reinterpret_cast<SDL_IOStream*>(file));
}

size_t AssetFileInterface::Read(void* buffer, size_t size, Rml::FileHandle file)
{
    return file ? SDL_ReadIO(reinterpret_cast<SDL_IOStream*>(file), buffer, size) : 0;
}

bool AssetFileInterface::Seek(Rml::FileHandle file, long offset, int origin)
{
    if (!file) return false;
    auto* stream = reinterpret_cast<SDL_IOStream*>(file);
    Sint64 base;
    switch (origin)
    {
        case SEEK_SET: base = 0; break;
        case SEEK_CUR: base = SDL_TellIO(stream); break;
        case SEEK_END: base = SDL_GetIOSize(stream); break;
        default: return false;
    }
    if (base < 0 || (offset < 0 && offset < -base) ||
        (offset > 0 && base > std::numeric_limits<Sint64>::max() - offset)) return false;
    const Sint64 TARGET = base + offset;
    // Memory streams may clamp an out-of-range seek rather than report failure.
    return SDL_SeekIO(stream, TARGET, SDL_IO_SEEK_SET) == TARGET;
}

size_t AssetFileInterface::Tell(Rml::FileHandle file)
{
    const auto position = file ? SDL_TellIO(reinterpret_cast<SDL_IOStream*>(file)) : -1;
    return position < 0 ? 0 : static_cast<size_t>(position);
}

size_t AssetFileInterface::Length(Rml::FileHandle file)
{
    const auto length = file ? SDL_GetIOSize(reinterpret_cast<SDL_IOStream*>(file)) : -1;
    return length < 0 ? 0 : static_cast<size_t>(length);
}
