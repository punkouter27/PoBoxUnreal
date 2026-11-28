#pragma once

// URLab / MuJoCo headers warn in every including file (MuJoCo's mjsan.h redefines UE's ASAN_* macros: C4005; URLab's
// generated option defaults: C4305). Suppress for those headers only, so this module builds with 0 warnings.
#include "CoreMinimal.h"

#if defined(_MSC_VER) && !defined(__clang__)
	#define POBOX_MUJOCO_INCLUDES_START THIRD_PARTY_INCLUDES_START __pragma(warning(disable: 4005 4305))
#else
	#define POBOX_MUJOCO_INCLUDES_START THIRD_PARTY_INCLUDES_START
#endif
#define POBOX_MUJOCO_INCLUDES_END THIRD_PARTY_INCLUDES_END
