// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

class FName;
class FString;

namespace UE::Doodle
{
namespace Analytics
{

/** Records that a doodle overlay was opened. InContext describes where the overlay is hosted. */
void RecordStarted(const FString& InContext);

/** Records that the doodle drawing was successfully shared to the share target with the given name. InContext describes where the overlay is hosted. */
void RecordShared(FName InShareTargetName, const FString& InContext);

/** Records that the user erased all the drawings. InContext describes where the overlay is hosted. */
void RecordClearAll(const FString& InContext);

/** Records that a world bookmark holding a doodle drawing was loaded */
void RecordLoadWorldBookmark();

} // Analytics
} // UE::Doodle
