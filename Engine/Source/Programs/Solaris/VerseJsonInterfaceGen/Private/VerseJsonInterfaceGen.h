// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

namespace uLang {
class CDiagnostics;
class CSemanticProgram;
}

struct FVerseJsonInterfaceGen
{
	void operator()(const uLang::CSemanticProgram&, uLang::CDiagnostics&) const;
};
