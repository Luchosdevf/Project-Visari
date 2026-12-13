#pragma once
#include <cstddef>

struct SDL_Window;
class ShaderProgress {
public:
    explicit ShaderProgress(bool interactive);
    ~ShaderProgress();
    ShaderProgress(const ShaderProgress&) = delete;
    ShaderProgress& operator=(const ShaderProgress&) = delete;
    void update(std::size_t done, std::size_t total);

private:
    SDL_Window* window = nullptr;
    unsigned next_draw = 0;
    bool scanning = true;
};
