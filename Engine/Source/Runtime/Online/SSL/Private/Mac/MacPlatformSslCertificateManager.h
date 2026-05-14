// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_SSL

#include "SslCertificateManager.h"

// Mac uses the default SSL certificate manager implementation
using FPlatformSslCertificateManager = FSslCertificateManager;

#endif
