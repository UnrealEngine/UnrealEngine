// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

namespace UE::FileSandboxCore
{
struct FDeleteSandboxByDirectoryArgs;
struct FDeleteSandboxByNameArgs;
struct FDeleteSandboxResult;
struct FLeaveSandboxArgs;
struct FLoadSandboxByDirectoryArgs;
struct FLoadSandboxByNameArgs;
struct FNewSandboxArgs;
	
struct FLoadSandboxError;
struct FNewSandboxError;
struct FSandboxCreationResult;
	
template<typename TErrorType>
struct TSandboxCreationResult;
using FNewSandboxResult = TSandboxCreationResult<FNewSandboxError>;
using FLoadSandboxResult = TSandboxCreationResult<FLoadSandboxError>;
}