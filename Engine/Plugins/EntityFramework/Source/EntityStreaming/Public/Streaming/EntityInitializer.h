// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "EntityStreamingFwd.h"
#include "Misc/Timeout.h"

struct FStreamingCellInstance;

class IEntityInitializer
{
public:
	enum class EMode
	{
		Initialize,
		Uninitialize
	};

	struct FParams
	{
		EMode Mode;
		FStreamingCellInstance* InitializeCell;
#if WITH_EDITOR
		int32 PIEInstanceID;
#endif
		UWorld* World;
	};

	IEntityInitializer(const FParams& InParams);
	virtual ~IEntityInitializer();

	/** Update function that returns true once completed */
	virtual bool Update(const UE::FTimeout& InTimeout) = 0;

	const FParams Params;

private:
	void UpdateServerVisibility();
};
