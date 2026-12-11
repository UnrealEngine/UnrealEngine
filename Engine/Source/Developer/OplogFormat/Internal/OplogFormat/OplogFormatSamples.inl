// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// The compact binary bytes, as lowercase hex, that the C++ implementation of each OplogFormat class saves for the
// sample of the class that the tests construct. The classes are implemented in C++
// (Engine/Source/Developer/OplogFormat) and in C# (Engine/Source/Programs/Shared/EpicGames.OplogFormat), and the tests
// of both implementations are built from this file:
//   - C++: Engine/Source/Developer/Cooker/Tests/CookOplogFormatTests.cpp includes it. The test checks that its sample
//     saves as these bytes, and that these bytes load as its sample.
//   - C#: Engine/Source/Programs/Shared/EpicGames.OplogFormat.Tests embeds it and reads the OPLOGFORMAT_SAMPLE lines.
//     The test checks that its sample saves the same fields as these bytes hold, and that these bytes load as its
//     sample. The bytes that C# saves can differ, because its writer does not choose uniform arrays and objects.
//
// When a schema changes, change both implementations and the sample in both tests, then replace the line here with
// the one that the failing C++ test logs.
//
// One line per class: OPLOGFORMAT_SAMPLE(<name of the C# class>, "<hex>")

OPLOGFORMAT_SAMPLE(OplogAttachmentGenerated, "024090105061636b616765536176656448617368000102030405060708090a0b0c0d0e0f10111213840f496d706f72746564436c617373657301008d0549734d6170")
OPLOGFORMAT_SAMPLE(OplogAttachmentGenerator, "0366851147656e6572617465645061636b61676573520207272f47616d652f4d6170732f47656e657261746f72412f5f47656e6572617465645f2f43656c6c41272f47616d652f4d6170732f47656e657261746f72412f5f47656e6572617465645f2f43656c6c42")
OPLOGFORMAT_SAMPLE(OplogKeyGenerators, "033b850a47656e657261746f72732e0207152f47616d652f4d6170732f47656e657261746f7241152f47616d652f4d6170732f47656e657261746f7242")
OPLOGFORMAT_SAMPLE(OplogKeyReferencedUncookable, "03308512556e636f6f6b61626c655061636b616765731b0107182f47616d652f456469746f722f556e636f6f6b61626c6541")
