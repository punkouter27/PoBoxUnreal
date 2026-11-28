#include "BoxAlloc.h"

#include "HAL/MemoryBase.h"
#include "HAL/UnrealMemory.h"
#include <atomic>

namespace
{
	thread_local uint64 GThreadAllocs = 0;
	std::atomic<bool> GActive{ false };

	/** Forwards everything to the real allocator; counts allocating calls on the calling thread. */
	class FMallocCounting final : public FMalloc
	{
	public:
		explicit FMallocCounting(FMalloc* InInner) : Inner(InInner) {}
		virtual void* Malloc(SIZE_T Count, uint32 Alignment) override { ++GThreadAllocs; return Inner->Malloc(Count, Alignment); }
		virtual void* TryMalloc(SIZE_T Count, uint32 Alignment) override { ++GThreadAllocs; return Inner->TryMalloc(Count, Alignment); }
		virtual void* Realloc(void* Original, SIZE_T Count, uint32 Alignment) override { ++GThreadAllocs; return Inner->Realloc(Original, Count, Alignment); }
		virtual void* TryRealloc(void* Original, SIZE_T Count, uint32 Alignment) override { ++GThreadAllocs; return Inner->TryRealloc(Original, Count, Alignment); }
		virtual void* MallocZeroed(SIZE_T Count, uint32 Alignment) override { ++GThreadAllocs; return Inner->MallocZeroed(Count, Alignment); }
		virtual void* TryMallocZeroed(SIZE_T Count, uint32 Alignment) override { ++GThreadAllocs; return Inner->TryMallocZeroed(Count, Alignment); }
		virtual void Free(void* Original) override { Inner->Free(Original); }
		virtual SIZE_T QuantizeSize(SIZE_T Count, uint32 Alignment) override { return Inner->QuantizeSize(Count, Alignment); }
		virtual bool GetAllocationSize(void* Original, SIZE_T& SizeOut) override { return Inner->GetAllocationSize(Original, SizeOut); }
		virtual void Trim(bool bTrimThreadCaches) override { Inner->Trim(bTrimThreadCaches); }
		virtual void SetupTLSCachesOnCurrentThread() override { Inner->SetupTLSCachesOnCurrentThread(); }
		virtual void MarkTLSCachesAsUsedOnCurrentThread() override { Inner->MarkTLSCachesAsUsedOnCurrentThread(); }
		virtual void MarkTLSCachesAsUnusedOnCurrentThread() override { Inner->MarkTLSCachesAsUnusedOnCurrentThread(); }
		virtual void ClearAndDisableTLSCachesOnCurrentThread() override { Inner->ClearAndDisableTLSCachesOnCurrentThread(); }
		virtual void InitializeStatsMetadata() override { Inner->InitializeStatsMetadata(); }
		virtual void UpdateStats() override { Inner->UpdateStats(); }
		virtual void GetAllocatorStats(FGenericMemoryStats& Out) override { Inner->GetAllocatorStats(Out); }
		virtual void DumpAllocatorStats(FOutputDevice& Ar) override { Inner->DumpAllocatorStats(Ar); }
		virtual bool IsInternallyThreadSafe() const override { return Inner->IsInternallyThreadSafe(); }
		virtual bool ValidateHeap() override { return Inner->ValidateHeap(); }
		virtual const TCHAR* GetDescriptiveName() override { return TEXT("PoBoxCounting"); }
		virtual void OnPreFork() override { Inner->OnPreFork(); }
		virtual void OnPostFork() override { Inner->OnPostFork(); }
		virtual uint64 GetImmediatelyFreeableCachedMemorySize() const override { return Inner->GetImmediatelyFreeableCachedMemorySize(); }
		virtual uint64 GetTotalFreeCachedMemorySize() const override { return Inner->GetTotalFreeCachedMemorySize(); }

	private:
		FMalloc* Inner;
	};
}

bool BoxAlloc::Install()
{
	bool bExpected = false;
	if (!GActive.compare_exchange_strong(bExpected, true)) return true;
	// Never freed: frees of blocks made before the swap pass straight through to the same inner allocator.
	FMalloc* Counting = new FMallocCounting(UE::Private::GMalloc);
	UE::Private::GMalloc = Counting;	// UE 5.8: the writable global (the un-namespaced GMalloc is a const alias)
	if (GFixedMallocLocationPtr) *GFixedMallocLocationPtr = Counting;
	return true;
}

bool BoxAlloc::IsActive() { return GActive.load(); }
uint64 BoxAlloc::ThreadCount() { return GThreadAllocs; }
