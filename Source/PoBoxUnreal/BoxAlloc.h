#pragma once

// Allocation counting for the R34 "zero per-tick allocations in the policy and observation path" check.
// Off by default. -BoxSelfTest or -BoxProfile installs a thin proxy over GMalloc that counts every Malloc / Realloc on
// the calling thread (thread_local, no locks). The controller reads its own thread's counter around ComputeAndApply,
// which is exactly the policy + observation path on URLab's physics thread.

#include "CoreMinimal.h"

namespace BoxAlloc
{
	/** Wraps GMalloc once (idempotent). True when counting is active. */
	POBOXUNREAL_API bool Install();
	POBOXUNREAL_API bool IsActive();
	/** Allocations made so far by the calling thread (0 when inactive). */
	POBOXUNREAL_API uint64 ThreadCount();
}
