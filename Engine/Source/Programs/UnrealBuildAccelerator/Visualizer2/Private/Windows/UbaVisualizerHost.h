// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

// Optional embedding-host contract. No dependency on the UBA trace protocol.
// On an explicit source-link click, the child sends WM_COPYDATA to its parent
// (then the root host if different). dwData is RegisterWindowMessageW(MessageName).
// lpData contains this fixed-width header followed by pathChars UTF-16 code units,
// including a terminating NUL. Return 1 only when the host accepted the request;
// otherwise the child falls back to the Windows file association. Copy the data
// before returning if opening asynchronously. Never execute the path as a command.
namespace uba
{
	static constexpr const wchar_t* SourceOpenMessageName = L"UbaVisualizer.OpenSourceFile.v1";
	struct SourceOpenRequest
	{
		unsigned int version = 1;
		unsigned int line = 0, column = 0; // One-based; zero means unspecified.
		unsigned int pathChars = 0;
	};
	static_assert(sizeof(SourceOpenRequest) == 16);
}
