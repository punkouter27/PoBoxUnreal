#include "PoBoxUnreal.h"

#include "BoxAlloc.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Modules/ModuleManager.h"

DEFINE_LOG_CATEGORY(LogPoBox);

class FPoBoxUnrealModule : public FDefaultGameModuleImpl
{
public:
	virtual void StartupModule() override
	{
		// R34 evidence: count allocations in the policy + observation path (off unless asked: it wraps GMalloc)
		if (FParse::Param(FCommandLine::Get(), TEXT("BoxSelfTest")) || FParse::Param(FCommandLine::Get(), TEXT("BoxProfile")))
		{
			BoxAlloc::Install();
			UE_LOG(LogPoBox, Log, TEXT("allocation counting on (GMalloc proxied)"));
		}
	}
};

IMPLEMENT_PRIMARY_GAME_MODULE(FPoBoxUnrealModule, PoBoxUnreal, "PoBoxUnreal");
