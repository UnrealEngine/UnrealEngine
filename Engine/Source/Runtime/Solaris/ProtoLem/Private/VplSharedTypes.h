// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "CoreMinimal.h"

// Forward declarations
class FTileLine;

namespace Verse
{
	class FTile;
}

template <typename KeyType, typename ValueType>
struct TSRefMapKeyFuncs : public TDefaultMapKeyFuncs<KeyType, ValueType, false>
{
	static FORCEINLINE KeyType GetSetKey(TPair<KeyType, ValueType> const& Element) { return Element.Key; }
	static FORCEINLINE uint32  GetKeyHash(KeyType const& SharedRefKey) { return ::PointerHash(SharedRefKey.Get()); }
	static FORCEINLINE bool    Matches(KeyType const& A, KeyType const& B) { return (A == B); }
};

struct FTileLoc
{
	TSharedPtr<FTileLine> Line; 
	TSharedPtr<Verse::FTile> Tile;

	bool IsValid() const { return Line.IsValid(); }
};

class FTileRange
{
public:
	FTileRange()
		: _First()
		, _Last()
	{

	}

	FTileRange(const FTileLoc& First, const FTileLoc& Last)
		: _First(First)
		, _Last(Last)
	{
	}

	FTileRange(const FTileLoc& First)
		: _First(First)
		, _Last(First)
	{
	}

	const FTileLoc& GetFirst() const { return _First; }
	const FTileLoc& GetLast() const { return _Last; }

private:
	FTileLoc _First;
	FTileLoc _Last;
};
