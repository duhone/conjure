// Defer.ixx must also be imported for this to work. normaly get from Core.h and Core.ixx.
#pragma once

// Don't use lambda syntax. for convenience, just write a code block. i.e.
// defer({code here});
// TODO: c++26 use _ for var name
#define CR_defer_var_concat(a, b) a##b
#define CR_defer_var(line) CR_defer_var_concat(defer_var_, line)
#define defer(...)                                                                                           \
	CR::Engine::Core::Defer CR_defer_var(__COUNTER__) {                                                      \
		[&]() __VA_ARGS__                                                                                    \
	}