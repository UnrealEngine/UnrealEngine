// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "Containers/StringFwd.h"
#include "VerseVM/VVMCVars.h"
#include "VerseVM/VVMEmergentTypeCreator.h"
#include "VerseVM/VVMGlobalTrivialEmergentTypePtr.h"
#include "VerseVM/VVMProcedure.h"
#include "VerseVM/VVMRestValue.h"
#include "VerseVM/VVMReturnSlot.h"
#include "VerseVM/VVMStackAllocator.h"
#include "VerseVM/VVMType.h"

namespace Verse
{
struct FAbstractVisitor;
struct FMarkStackVisitor;
struct FOp;
struct VHeapFrame;
struct VProcedure;
struct VStackFrame;

// Common header for activation frames. VFrame is intentionally not a VCell; only VHeapFrame is
// GC-managed. VFrame cannot contain Registers[] because clang forbids inheriting from a class
// with a flexible array member.
//
// A procedure runs on a VHeapFrame if it has an instruction that can yield, meaning suspend the
// running task: a call to a <suspends> function, or a task instruction such as EndTask. A suspended
// task keeps its frames. Every other procedure runs on a VStackFrame, which is gone once it returns
// or is unwound; that includes a <suspends> function that calls no other. Only a procedure that can
// yield can call one that can, so:
// - A VHeapFrame's CallerFrame is null or a VHeapFrame.
// - A VStackFrame's CallerFrame is null, a VStackFrame or a VHeapFrame.
//
// IsStackFrame() tells the two apart by address. FStackAllocator hands out VStackFrames on heap
// alignment boundaries, and the VFrame of a VHeapFrame is never on one, because it follows the
// VCell header of a cell that is. Both kinds of frame assert this when they are constructed. It
// is not a bounds check because the GC and the debugger ask it without the context whose stack
// the frame would be on, and it does not read the frame because they also ask it of frames that
// have been popped.
struct AUTORTFM_DISABLE VFrame
{
	FOp* CallerPC{nullptr};
	VFrame* CallerFrame{nullptr};
	FReturnSlot ReturnSlot;
	TWriteBarrier<VProcedure> Procedure;
	uint32 NumRegisters{0};

	bool IsStackFrame() const
	{
		return IsAligned(this, FStackAllocator::Alignment);
	}

	// Registers[] starts immediately after the VFrame subobject in both concrete frame types.
	VRestValue* GetRegisters() { return reinterpret_cast<VRestValue*>(this + 1); }
	const VRestValue* GetRegisters() const { return reinterpret_cast<const VRestValue*>(this + 1); }

	// Used when a captured frame may outlive its caller.
	VHeapFrame& CloneAsHeapFrameWithoutCallerInfo(FAllocationContext Context);

	AUTORTFM_ENABLE COREUOBJECT_API void GetStackDescription(FStringBuilderBase& StringBuilder, const FOp* PC) const;

protected:
	template <typename ReturnSlotType>
	VFrame(FAllocationContext Context, FOp* InCallerPC, VFrame* InCallerFrame, ReturnSlotType InReturnSlot, VProcedure& InProcedure, VRestValue* RegistersOut)
		: CallerPC(InCallerPC)
		, CallerFrame(InCallerFrame)
		, ReturnSlot(Context, InReturnSlot)
		, Procedure(Context, InProcedure)
		, NumRegisters(InProcedure.NumRegisters)
	{
		for (uint32 RegisterIndex = 0; RegisterIndex < NumRegisters; ++RegisterIndex)
		{
			// TODO SOL-4222: Pipe through proper split depth here.
			new (&RegistersOut[RegisterIndex]) VRestValue(0);
		}
	}

	// Leniency clones return to the leniency runner, not the original caller.
	VFrame(FAllocationContext Context, VFrame& Other, VRestValue* RegistersOut)
		: ReturnSlot(Context, Other.ReturnSlot.Get(Context))
		, Procedure(Context, Other.Procedure.Get())
		, NumRegisters(Other.NumRegisters)
	{
		ReturnSlot.EffectToken.Set(Context, Other.ReturnSlot.EffectToken.Get(Context));
		const VRestValue* OtherRegisters = Other.GetRegisters();
		for (uint32 RegisterIndex = 0; RegisterIndex < NumRegisters; ++RegisterIndex)
		{
			// TODO SOL-4222: Pipe through proper split depth here.
			new (&RegistersOut[RegisterIndex]) VRestValue(0);
			// Get materializes placeholders so the clone and original share unbound values.
			RegistersOut[RegisterIndex].Set(Context, const_cast<VRestValue&>(OtherRegisters[RegisterIndex]).Get(Context));
		}
	}
};

static_assert(VERSE_HEAP_MIN_ALIGN % FStackAllocator::Alignment == 0 && Align(sizeof(VCell), alignof(VFrame)) % FStackAllocator::Alignment != 0,
	"VFrame::IsStackFrame needs the VFrame of a VHeapFrame to be misaligned for FStackAllocator");

// VCell must stay first so VCell metadata remains at offset 0.
struct AUTORTFM_DISABLE VHeapFrame : VCell
	, VFrame
{
private:
	template <typename TVisitor>
	void VisitReferencesImpl(TVisitor&);

protected:
	// DECLARE_DERIVED_VCPPCLASSINFO's __super check is ambiguous under multiple inheritance.
	auto CheckSuperClass() { return this; }
	COREUOBJECT_API void VisitInheritedAndNonInheritedReferences(::Verse::FAbstractVisitor& Visitor);
	COREUOBJECT_API void VisitInheritedAndNonInheritedReferences(::Verse::FMarkStackVisitor& Visitor);

public:
	using Super = VCell;
	COREUOBJECT_API static ::Verse::VCppClassInfo StaticCppClassInfo;

	COREUOBJECT_API static TGlobalTrivialEmergentTypePtr<&StaticCppClassInfo> GlobalTrivialEmergentType;
	COREUOBJECT_API static TGlobalHeapPtr<VHeapFrame> GlobalEmptyFrame;

	VRestValue Registers[];

	template <typename ReturnSlotType>
	static VHeapFrame& New(FAllocationContext Context, FOp* CallerPC, VHeapFrame* CallerFrame, ReturnSlotType ReturnSlot, VProcedure& Procedure)
	{
		const uint32 NumRegisters = Procedure.NumRegisters;
		const size_t Size = sizeof(VHeapFrame) + sizeof(VRestValue) * NumRegisters;
		return *new (Context.AllocateFastCell(Size)) VHeapFrame(Context, CallerPC, CallerFrame, ReturnSlot, Procedure);
	}

	static VHeapFrame& NewClone(FAllocationContext Context, VFrame& Other)
	{
		const size_t Size = sizeof(VHeapFrame) + sizeof(VRestValue) * Other.NumRegisters;
		return *new (Context.AllocateFastCell(Size)) VHeapFrame(Context, Other);
	}

	static void InitializeGlobals(FAllocationContext Context);

	// Null if Frame is null or a VStackFrame.
	static VHeapFrame* TryCast(VFrame* Frame)
	{
		return Frame && !Frame->IsStackFrame() ? static_cast<VHeapFrame*>(Frame) : nullptr;
	}

private:
	template <typename ReturnSlotType>
	VHeapFrame(FAllocationContext Context, FOp* CallerPC, VHeapFrame* InCallerFrame, ReturnSlotType ReturnSlot, VProcedure& Procedure)
		: VCell(Context, &GlobalTrivialEmergentType.Get(Context))
		, VFrame(Context, CallerPC, InCallerFrame, ReturnSlot, Procedure, Registers)
	{
		checkSlow(!IsStackFrame());
		Context.RunWriteBarrier(InCallerFrame);
	}

	VHeapFrame(FAllocationContext Context, VFrame& Other)
		: VCell(Context, &GlobalTrivialEmergentType.Get(Context))
		, VFrame(Context, Other, Registers)
	{
		checkSlow(!IsStackFrame());
	}
};

// Bump-allocated frame. Active raw references must not outlive its stack allocation.
struct AUTORTFM_DISABLE VStackFrame : VFrame
{
	VRestValue Registers[];

	template <typename ReturnSlotType>
	static VStackFrame* TryNew(FAllocationContext Context, FOp* CallerPC, VFrame* CallerFrame, ReturnSlotType ReturnSlot, VProcedure& Procedure)
	{
		const size_t Size = sizeof(VStackFrame) + sizeof(VRestValue) * Procedure.NumRegisters;
		void* Memory = Context.AllocateStackFrame(Size);
		if (UNLIKELY(!Memory))
		{
			return nullptr;
		}
		return new (Memory) VStackFrame(Context, CallerPC, CallerFrame, ReturnSlot, Procedure);
	}

private:
	template <typename ReturnSlotType>
	VStackFrame(FAllocationContext Context, FOp* CallerPC, VFrame* InCallerFrame, ReturnSlotType ReturnSlot, VProcedure& Procedure)
		: VFrame(Context, CallerPC, InCallerFrame, ReturnSlot, Procedure, Registers)
	{
		checkSlow(IsStackFrame());
	}
};

struct VFramePtr;

namespace Detail
{
template <>
struct TAutoRTFMWriteFlagsFor<VFramePtr>
{
	static constexpr AutoRTFM::EWriteFlags Value = AutoRTFM::EWriteFlags::CustomRollback | AutoRTFM::EWriteFlags::CustomFlag0 | AutoRTFM::EWriteFlags::CustomFlag1;
};
} // namespace Detail

// A frame referred to from the heap. It runs the write barrier for a VHeapFrame, and only a VHeapFrame is visited:
// a VStackFrame is not a cell, and whatever holds this can outlive it.
struct AUTORTFM_DISABLE VFramePtr
{
	VFramePtr() = default;

	VFramePtr(FAccessContext Context, VFrame* InFrame)
	{
		Set(Context, InFrame);
	}

	AUTORTFM_ENABLE VFrame* Get() const
	{
		return Frame;
	}

	// Null if this is null or a VHeapFrame.
	VStackFrame* TryGetStackFrame() const
	{
		return Frame && Frame->IsStackFrame() ? static_cast<VStackFrame*>(Frame) : nullptr;
	}

	void Set(FAccessContext Context, VFrame* InFrame)
	{
		Context.RunWriteBarrier(VHeapFrame::TryCast(InFrame));
		Frame = InFrame;
	}

	void SetTransactionally(FAccessContext Context, VFrame* InFrame)
	{
		Context.RunWriteBarrier(VHeapFrame::TryCast(InFrame));
		AutoRTFM::Assign(Frame, InFrame, AutoRTFMWriteFlagsFor<VFramePtr>);
	}

	void Reset()
	{
		Frame = nullptr;
	}

	template <typename TVisitor>
	friend void Visit(TVisitor& Visitor, VFramePtr& Value)
	{
		VCell* HeapFrame = VHeapFrame::TryCast(Value.Frame);
		Visitor.Visit(HeapFrame, TEXT("Frame"));
	}

private:
	VFrame* Frame{nullptr};
};

inline VHeapFrame& VFrame::CloneAsHeapFrameWithoutCallerInfo(FAllocationContext Context)
{
	return VHeapFrame::NewClone(Context, *this);
}

template <typename ReturnSlotType>
AUTORTFM_DISABLE V_FORCEINLINE VFrame* TryMakeFrameForProcedure(FAllocationContext Context, FOp* CallerPC, VFrame* CallerFrame, ReturnSlotType ReturnSlot, VProcedure& Procedure)
{
	if (Procedure.bNeedsHeapFrame || UNLIKELY(GAlwaysAllocateHeapFrames))
	{
		V_DIE_IF(CallerFrame && CallerFrame->IsStackFrame());
		return &VHeapFrame::New(Context, CallerPC, static_cast<VHeapFrame*>(CallerFrame), ReturnSlot, Procedure);
	}
	return VStackFrame::TryNew(Context, CallerPC, CallerFrame, ReturnSlot, Procedure);
}

} // namespace Verse

#endif
