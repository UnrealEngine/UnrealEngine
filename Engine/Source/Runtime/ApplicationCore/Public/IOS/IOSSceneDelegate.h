// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#import <UIKit/UIKit.h>

#ifndef SWIFT_IMPORT
APPLICATIONCORE_API
#endif
@interface IOSSceneDelegate : UIResponder <UIWindowSceneDelegate>

@property (strong, nonatomic) UIWindow *window;

@end
