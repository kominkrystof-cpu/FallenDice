#pragma once

#include "Renderer.hpp"

#include <memory>

namespace fd {

std::unique_ptr<Renderer> makeSdlRenderer();

} // namespace fd
