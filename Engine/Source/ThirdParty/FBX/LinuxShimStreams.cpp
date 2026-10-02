// Copyright Epic Games, Inc. All Rights Reserved.

// Linked into libfbxsdk_ue.so by BuildLinuxShim.sh; not part of any UE module.
//
// libfbxsdk.a was compiled with GCC 9 headers, where std::stringstream and std::ostringstream have a separate
// default constructor (LWG 2193). The sysroot's GCC 8 libstdc++ has only the openmode constructors, whose default
// argument constructs the same way, so the shim defines the two symbols itself instead of leaving them for the
// host's libstdc++, which lacks them before GCC 9. The version script keeps them local.

#include <new>
#include <sstream>

extern "C"
{
	void _ZNSt18basic_stringstreamIcSt11char_traitsIcESaIcEEC1Ev(std::stringstream* Stream)
	{
		new (Stream) std::stringstream(std::ios_base::in | std::ios_base::out);
	}

	void _ZNSt19basic_ostringstreamIcSt11char_traitsIcESaIcEEC1Ev(std::ostringstream* Stream)
	{
		new (Stream) std::ostringstream(std::ios_base::out);
	}
}
