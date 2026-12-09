// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Scripting/WorldPartitionBuildLogCapture.h"

#include "Internationalization/Regex.h"
#include "Logging/LogVerbosity.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/CString.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/ScopeLock.h"

namespace UE::NavigationEditor
{

namespace Private
{
	const FName WorldPartitionEditorLogCategory(TEXT("LogWorldPartitionEditor"));
	// @todo the World Partition editor module reports a failed builder only as "see log"; this scrape of its log relay goes
	// when FRunBuilderParams returns the child's log path and error lines. Until then a change to the dump's wording makes the capture
	// miss both, and the raise carries the module's reason alone, without the "Builder log:" line
	// the module's failure dump: a path line opens it, each child line follows behind a relay prefix, an end marker closes it
	const TCHAR* const LogPathLinePrefix = TEXT("#### BEGIN COMMANDLET OUTPUT (from ");
	const TCHAR* const LogPathLineSuffix = TEXT(") ####");
	const TCHAR* const RelayedLinePrefix = TEXT("#### COMMANDLET OUTPUT >> ");
	const TCHAR* const EndMarkerLine = TEXT("#### END COMMANDLET OUTPUT ####");
	// a child log line's own verbosity token, the pattern the module reads to pick its relay verbosity
	const TCHAR* const ChildVerbosityPattern = TEXT("^(?:\\[.*\\])?\\w*:\\s(\\w*):\\s");
}

FScopedWorldPartitionBuildLogCapture::FScopedWorldPartitionBuildLogCapture()
	: ChildVerbosityRegex(Private::ChildVerbosityPattern)
{
	GLog->AddOutputDevice(this);
}

FScopedWorldPartitionBuildLogCapture::~FScopedWorldPartitionBuildLogCapture()
{
	GLog->RemoveOutputDevice(this);
}

void FScopedWorldPartitionBuildLogCapture::Serialize(const TCHAR* V, const ELogVerbosity::Type Verbosity, const FName& Category)
{
	// the verbosity a device sees can be rewritten by the feedback context (-ErrorsAsWarnings), so only the text decides
	if (Category != Private::WorldPartitionEditorLogCategory)
	{
		return;
	}
	FString Line(V);
	Line.TrimStartAndEndInline();
	FScopeLock ScopeLock(&Lock);
	if (Line.StartsWith(Private::LogPathLinePrefix) && Line.EndsWith(Private::LogPathLineSuffix))
	{
		LogPath = Line.Mid(FCString::Strlen(Private::LogPathLinePrefix)
			, Line.Len() - FCString::Strlen(Private::LogPathLinePrefix) - FCString::Strlen(Private::LogPathLineSuffix));
		bInsideDump = true;
	}
	else if (Line == Private::EndMarkerLine)
	{
		bInsideDump = false;
	}
	else if (bInsideDump && Line.StartsWith(Private::RelayedLinePrefix))
	{
		Line.RightChopInline(FCString::Strlen(Private::RelayedLinePrefix));
		Line.TrimStartInline();
		FRegexMatcher Matcher(ChildVerbosityRegex, Line);
		if (Matcher.FindNext())
		{
			const ELogVerbosity::Type ChildVerbosity = ParseLogVerbosityFromString(Matcher.GetCaptureGroup(1));
			if (ChildVerbosity == ELogVerbosity::Error || ChildVerbosity == ELogVerbosity::Fatal)
			{
				ErrorLines.Add(MoveTemp(Line));
			}
		}
	}
}

FString FScopedWorldPartitionBuildLogCapture::GetLogPath() const
{
	FScopeLock ScopeLock(&Lock);
	return LogPath;
}

TArray<FString> FScopedWorldPartitionBuildLogCapture::GetErrorLines() const
{
	FScopeLock ScopeLock(&Lock);
	return ErrorLines;
}

FString FScopedWorldPartitionBuildLogCapture::Describe(const FString& Reason) const
{
	FScopeLock ScopeLock(&Lock);
	if (LogPath.IsEmpty() && ErrorLines.IsEmpty())
	{
		return Reason;
	}
	FString Text = Reason;
	if (!LogPath.IsEmpty())
	{
		Text += FString::Printf(TEXT("\nBuilder log: %s"), *LogPath);
	}
	const int32 DescribedCount = FMath::Min(ErrorLines.Num(), MaxDescribedLines);
	for (int32 Index = 0; Index < DescribedCount; ++Index)
	{
		Text += TEXT("\n") + ErrorLines[Index];
	}
	if (ErrorLines.Num() > DescribedCount)
	{
		Text += FString::Printf(TEXT("\n... %d more error lines in the builder log"), ErrorLines.Num() - DescribedCount);
	}
	return Text;
}

} // namespace UE::NavigationEditor
