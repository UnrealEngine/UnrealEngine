// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AutoRTFM/Defines.h"
#include "uLang/Common/Containers/SharedPointer.h"

namespace uLang
{
	class CProgramBuildManager;
}

/* IVplIde
 ****************************************************************************/

/**
 * Controller interface for the VPL to interact with the compiler toolchain (getting errors, etc.).
 * @TODO: Merge ISolIdeDataSource into this.
 */
class IVplIde
{
public:
	/** 
	 *  Accessor for the shared symbol table, used by the IDE (and compiler toolchain).
	 */
//	virtual const uLang::TSRef<uLang::CSymbolTable>& GetSymbolTable() const = 0;

	/**
	 * Accessor for the build manager (which maintains the persistent program database, etc.).
	 */
	AUTORTFM_DISABLE virtual uLang::TSRef<uLang::CProgramBuildManager> GetBuildManagerRef() const = 0;

	/** 
	 * This API call exists since we need to allow for this interface to also set the appropriate build manager.
	 * 
	 * @param InBuildManager 
	 */
	AUTORTFM_DISABLE virtual void SetBuildManagerRef(const uLang::TSRef<uLang::CProgramBuildManager>& InBuildManager) = 0;
};
