// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

class ISourceControlHost;

/** Answers source control with the editor's worlds and levels, the engine analytics and blueprint script errors. */
ISourceControlHost& GetSourceControlEditorHost();
