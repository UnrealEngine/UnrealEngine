// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

class ISourceControlHost;

/** Answers source control with the editor's worlds and levels, the engine analytics and blueprint script errors. */
ISourceControlHost& GetSourceControlEditorHost();
