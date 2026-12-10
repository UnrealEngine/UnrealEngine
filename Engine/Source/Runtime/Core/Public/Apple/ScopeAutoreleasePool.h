// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#import <Foundation/NSAutoreleasePool.h>

#ifdef __OBJC__
#if !__has_feature(objc_arc)

class FScopeAutoreleasePool
{
public:

	FScopeAutoreleasePool()
	{
		Pool = [[NSAutoreleasePool alloc] init];
	}
	
	FScopeAutoreleasePool(const FScopeAutoreleasePool&) = delete;

	~FScopeAutoreleasePool()
	{
		[Pool release];
	}
	
	FScopeAutoreleasePool& operator =(const FScopeAutoreleasePool&) = delete;

private:

	NSAutoreleasePool*	Pool;
};

#define SCOPED_AUTORELEASE_POOL const FScopeAutoreleasePool UE_JOIN(Pool,__LINE__);

#endif // !__has_feature(objc_arc)
#endif // __OBJC__
