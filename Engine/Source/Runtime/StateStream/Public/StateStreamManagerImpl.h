// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "StateStream.h"
#include "StateStreamManager.h"
#include "Tasks/Task.h"

#define UE_API STATESTREAM_API

////////////////////////////////////////////////////////////////////////////////////////////////////
// State stream debug elements to get information
// about what remains to convert to state stream 

class FStateStreamDebugElements
{
public:
	// Add N debug elements given a type 
	void AddDebugElements(const FString& ElementType, const uint32 NumElements)
	{
		if (uint32* ElementCount = DebugElementsCounts.Find(ElementType))
		{
			*ElementCount += NumElements;
		}
		else
		{
			DebugElementsCounts.Add(ElementType, NumElements);
		}
	}
	
	// Reset all the debug elements 
	void ResetDebugElements()
	{
		DebugElementsCounts.Reset();
	}
	
	// Draw the debug elements to the renderer 
	void DrawDebugElements(const FString& DebubName, IStateStreamDebugRenderer& DebugRenderer) const;
	
	// Get the debug elements counts 
	const TMap<FString,uint32>& GetDebugElements() const { return DebugElementsCounts; }

private : 
	
	// Number of debug elements per type 
	TMap<FString,uint32> DebugElementsCounts;
};

////////////////////////////////////////////////////////////////////////////////////////////////////
// StateStreamManager implementation. 
// This type should only be known render side.

class FStateStreamManagerImpl : public IStateStreamManager
{
public:
	//~ Begin IStateStreamManager interface
	UE_API virtual void Game_BeginTick() override;
	UE_API virtual void Game_EndTick(double AbsoluteTime) override;
	UE_API virtual void Game_Exit() override;
	UE_API virtual bool Game_IsInTick() override;
	UE_API virtual void* Game_GetStreamPointer(uint32 Id) override;
	UE_API virtual void Game_DebugRender(IStateStreamDebugRenderer& Renderer) override;
	//~ End IStateStreamManager interface

	// Register new state streams into manager.
	// TakeOwnership true means that manager will delete stream when shutting down
	UE_API void Render_Register(IStateStream& Stream, bool TakeOwnership);

	// Register dependency between state streams given their ids. FromId will depend on ToId
	UE_API void Render_RegisterDependency(uint32 FromId, uint32 ToId);
	
	// Register dependency between state streams given their interfaces. From will depend on To
	UE_API void Render_RegisterDependency(IStateStream& From, IStateStream& To);

	// Called at the beginning of a render frame. AbsolutTime is the amount of time the render frame consumes
	UE_API void Render_Update(double AbsoluteTime);

	// Called before Render thread exits
	UE_API void Render_Exit();

	// Garbage collect all the unnecessary ticks/data within each streams
	UE_API void Render_GarbageCollect(bool AsTask = false);

	// Get state stream from id
	UE_API IStateStream* Render_GetStream(uint32 Id);
	
	// Get the debug render commands 
	UE_API static FStateStreamDebugElements& GetDebugRenderCommands();
	
	// Get the debug scene proxies 
	UE_API FStateStreamDebugElements& GetDebugSceneProxies();
	
	UE_API virtual ~FStateStreamManagerImpl() override;
	
private:
	
	// Small structure used to list the state streams available in the manager 
	struct StateStreamRec
	{
		IStateStream* Stream;
		bool Owned;
	};
	
	// List of state streams available in the manager 
	TArray<StateStreamRec> StateStreams;
	
	// List of state streams for each registered state stream id. 
	// This will allow fast lookup to retrieve a state stream given an id
	TArray<IStateStream*> StateStreamsLookup;
	
	// Bool to check if we are currently in between the begin and the end tick
	bool bIsInTick = false;
	
	// Bool to check if the game has already been exited on the GT side
	bool bGameExited = false;
	
	// Bool to check if the game has already been exited on the RT side
	bool bRenderExited = false;

	// Async task to perform the garbage collection
	UE::Tasks::FTask GarbageCollectTask;
	
	// Render commands debug data to keep track of the remaining commands to be converted to state stream
	static FStateStreamDebugElements DebugRenderCommands;
	
	// Scene proxies debug data to keep track of the remaining proxies to be converted to state stream
	FStateStreamDebugElements DebugSceneProxies;
};

////////////////////////////////////////////////////////////////////////////////////////////////////

#undef UE_API
