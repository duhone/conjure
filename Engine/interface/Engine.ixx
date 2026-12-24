module;

#include <GLFW/glfw3.h>
#include <glm/glm.hpp>

export module CR.Engine;

export import CR.Engine.Core;
export import CR.Engine.Platform;
export import CR.Engine.Compression;
export import CR.Engine.Assets;
export import CR.Engine.Input;
export import CR.Engine.Audio;
export import CR.Engine.Graphics;

module :private;
