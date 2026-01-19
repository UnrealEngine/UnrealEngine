// Copyright Epic Games, Inc. All Rights Reserved.

#include "StateStreamManagerImpl.h"
#include "StateStreamCreator.h"
#include "StateStreamDebugRenderer.h"

#define STATE_STREAM_DEBUG_CREATE_DESTROY 0

void FStateStreamDebugElements::DrawDebugElements(const FString& DebugName, IStateStreamDebugRenderer& DebugRenderer) const
{
	TStringBuilder<1024> DebugLine;
			
	const int32 NumElementCounts = DebugElementsCounts.Num();
	if (NumElementCounts == 0)
	{
		return;
	}
	const float NumElementColumns = FMath::Min(10.0f, NumElementCounts);
	const int32 NumElementRows = FMath::CeilToInt32(NumElementCounts / NumElementColumns);
	
	// Display the number of elements
	DebugLine.Reset();
	DebugLine.Appendf(TEXT("Num %s = %d"), *DebugName, NumElementCounts);
	DebugRenderer.DrawText(*DebugLine, FColor::Blue);
	
	// Display per element informations
	auto ElementIterator = DebugElementsCounts.CreateConstIterator();
	for (int32 ColumnIndex = 0; ColumnIndex < NumElementColumns; ++ColumnIndex)
	{
		DebugLine.Reset();
		DebugLine.Appendf(TEXT("%s : "), *DebugName);
		for (int32 RowIndex = 0; RowIndex < NumElementRows; ++RowIndex)
		{
			if (ElementIterator)
			{
				DebugLine.Appendf(TEXT("[%s | %d]"), *ElementIterator.Key(), ElementIterator.Value());
				UE_LOG(LogTemp, Log, TEXT("%s : [%s | %d]"), *DebugName, *ElementIterator.Key(), ElementIterator.Value());
				++ElementIterator;
			}
		}
		DebugRenderer.DrawText(*DebugLine, FColor::Orange);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FStateStreamDebugElements FStateStreamManagerImpl::DebugRenderCommands;

FStateStreamDebugElements& FStateStreamManagerImpl::GetDebugRenderCommands()
{
	return DebugRenderCommands;
}

FStateStreamDebugElements& FStateStreamManagerImpl::GetDebugSceneProxies()
{
	return DebugSceneProxies;
}

void FStateStreamManagerImpl::Game_BeginTick()
{
	check(!bIsInTick);
	check (!bGameExited);
	bIsInTick = true;
	for (const StateStreamRec& Rec : StateStreams)
	{
		Rec.Stream->Game_BeginTick();
	}
}

void FStateStreamManagerImpl::Game_EndTick(double AbsoluteTime)
{
	check(bIsInTick);
	bIsInTick = false;
	for (const StateStreamRec& Rec : StateStreams)
	{
		Rec.Stream->Game_EndTick(AbsoluteTime);
	}
}

void FStateStreamManagerImpl::Game_Exit()
{
	check(!bIsInTick);
	for (const StateStreamRec& Rec : StateStreams)
	{
		Rec.Stream->Game_Exit();
	}
	bGameExited = true;
	
	// Reset all the scene proxies at the end of the game since 
	// we are monitoring all the registered proxies during 
	// the full game life time
	DebugSceneProxies.ResetDebugElements();
}

bool FStateStreamManagerImpl::Game_IsInTick()
{
	return bIsInTick;
}

void* FStateStreamManagerImpl::Game_GetStreamPointer(uint32 Id)
{
	check(Id < uint32(StateStreamsLookup.Num()));
	return StateStreamsLookup[Id]->Game_GetVoidPointer();
}

void FStateStreamManagerImpl::Render_Register(IStateStream& Stream, bool TakeOwnership)
{
	StateStreamRec Rec { &Stream, TakeOwnership };
	StateStreams.Add(Rec);
	
	uint32 Id = Stream.GetId();
	if (uint32(StateStreamsLookup.Num()) <= Id)
	{
		StateStreamsLookup.SetNum(Id+1);
	}
	check(StateStreamsLookup[Id] == nullptr);
	StateStreamsLookup[Id] = &Stream;
}

void FStateStreamManagerImpl::Render_RegisterDependency(uint32 FromId, uint32 ToId)
{
	// TODO
}

void FStateStreamManagerImpl::Render_RegisterDependency(IStateStream& From, IStateStream& To)
{
	Render_RegisterDependency(From.GetId(), To.GetId());
}

void FStateStreamManagerImpl::Render_Update(double AbsoluteTime)
{
#if STATE_STREAM_DEBUG_CREATE_DESTROY
	static uint32 Counter = 0;
	++Counter;
	for (const StateStreamRec& Rec : StateStreams)
	{
		Rec.Stream->Render_Enable(((Counter/100) % 2) ? true : false);
	}
#endif

	for (const StateStreamRec& Rec : StateStreams)
	{
		Rec.Stream->Render_Update(AbsoluteTime);
	}

	for (const StateStreamRec& Rec : StateStreams)
	{
		Rec.Stream->Render_PostUpdate();
	}
}

void FStateStreamManagerImpl::Render_Exit()
{
	GarbageCollectTask.Wait();

	for (const StateStreamRec& Rec : StateStreams)
	{
		Rec.Stream->Render_Exit();
	}
	bRenderExited = true;
}

void FStateStreamManagerImpl::Render_GarbageCollect(bool AsTask)
{
	GarbageCollectTask.Wait();

	auto Func = [this]()
		{
			for (const StateStreamRec& Rec : StateStreams)
			{
				Rec.Stream->Render_GarbageCollect();
			}
		};
	if (AsTask)
	{
		GarbageCollectTask = UE::Tasks::Launch(UE_SOURCE_LOCATION, MoveTemp(Func));
	}
	else
	{
		Func();
	}
}

IStateStream* FStateStreamManagerImpl::Render_GetStream(uint32 Id)
{
	check(Id < uint32(StateStreamsLookup.Num()));
	return StateStreamsLookup[Id];
}

void FStateStreamManagerImpl::Game_DebugRender(IStateStreamDebugRenderer& Renderer)
{
	TStringBuilder<1024> DebugLine;
	
	// Display the number of state streams
	DebugLine.Reset();
	DebugLine.Appendf(TEXT("Num State streams = %d"), StateStreams.Num());
	Renderer.DrawText(*DebugLine, FColor::Blue);
	
	// Display per state stream informations
	for (const StateStreamRec& Rec : StateStreams)
	{
		Rec.Stream->Game_DebugRender(Renderer);
	}
	// Draw the render commands and scene proxies debug data
	DebugRenderCommands.DrawDebugElements(FString("Render command"), Renderer);
	DebugSceneProxies.DrawDebugElements(FString("Scene proxies"), Renderer);
	
	// Reset the render commands debug elements every frame after using them
	DebugRenderCommands.ResetDebugElements();
}

FStateStreamManagerImpl::~FStateStreamManagerImpl()
{
	for (const StateStreamRec& Rec : StateStreams)
	{
		if (Rec.Owned)
		{
			delete Rec.Stream;
		}
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FStateStreamCreator* FStateStreamCreator::First;

FStateStreamCreator::FStateStreamCreator(uint32 Id_, FRegisterFunction&& InRegisterFunction, FUnregisterFunction&& InUnregisterFunction)
:	RegisterFunction(MoveTemp(InRegisterFunction))
,	UnregisterFunction(MoveTemp(InUnregisterFunction))
,	Id(Id_)
{
	Prev = nullptr;
	for (FStateStreamCreator* It=First; It; It=It->Next)
	{
		if (Id < It->Id)
			break;
		Prev = It;
	}

	if (!Prev)
	{
		Next = First;
		First = this;
	}
	else
	{
		Next = Prev->Next;
		Prev->Next = this;
	}

	if (Next)
	{
		Next->Prev = this;
	}
}

FStateStreamCreator::~FStateStreamCreator()
{
	if (Next)
	{
		Next->Prev = Prev;
	}

	if (Prev)
	{
		Prev->Next = Next;
	}
	else
	{
		First = Next;
	}

	Next = nullptr;
	Prev = nullptr;
}

void FStateStreamCreator::RegisterStateStreams(const FStateStreamRegisterContext& Context)
{
	for (FStateStreamCreator* It=First; It; It=It->Next)
	{
		It->RegisterFunction(Context);
	}
}

void FStateStreamCreator::UnregisterStateStreams(const FStateStreamUnregisterContext& Context)
{
	for (FStateStreamCreator* It=First; It; It=It->Next)
	{
		It->UnregisterFunction(Context);
	}
}

void FStateStreamRegisterContext::Register(IStateStream& StateStream, bool TakeOwnership) const
{
	Manager.Render_Register(StateStream, TakeOwnership);
}

void FStateStreamRegisterContext::RegisterDependency(uint32 FromId, uint32 ToId) const
{
	Manager.Render_RegisterDependency(FromId, ToId);
}

////////////////////////////////////////////////////////////////////////////////////////////////////
