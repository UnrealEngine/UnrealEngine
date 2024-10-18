// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/AssertionMacros.h"
#include "MuR/Ptr.h"
#include "MuR/RefCounted.h"
#include "MuR/Serialisation.h"
#include "MuR/SerialisationPrivate.h"


namespace mu
{

    /** Container for text string data. */
    class MUTABLERUNTIME_API String : public Resource
	{
	public:

		//-----------------------------------------------------------------------------------------
		// Life cycle
		//-----------------------------------------------------------------------------------------

		String(const FString&);

		//! Deep clone this string.
		Ptr<String> Clone() const;

		// Resource interface
		int32 GetDataSize() const override;

		//-----------------------------------------------------------------------------------------
		// Own interface
		//-----------------------------------------------------------------------------------------

		//! Get the string data.
		const FString& GetValue() const;

	protected:

		//! Forbidden. Manage with the Ptr<> template.
		~String() {}

	public:

		//!
		FString Value;

		//!
		inline bool operator==(const String& o) const
		{
			return (Value == o.Value);
		}

	};

}

