// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "SslCertificateManager.h"

#if WITH_SSL

// iOS uses the default SSL certificate manager (system certificate store via SecureTransport)
using FPlatformSslCertificateManager = FSslCertificateManager;

#endif
