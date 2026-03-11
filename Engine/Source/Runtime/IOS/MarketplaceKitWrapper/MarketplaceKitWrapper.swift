// Copyright Epic Games, Inc. All Rights Reserved.

import Foundation
#if canImport(MarketplaceKit)
import MarketplaceKit
#endif
import os

@objc
enum AppDistributorType : Int
{
	case AppStore
	case TestFlight
	case Marketplace
	case Web
	case Other
	case NotAvailable
}

@objcMembers class AppDistributorWrapper : NSObject
{
	public static func getCurrent(CompletionHandler: @escaping (AppDistributorType, String) -> Void)
	{
		Task
		{
#if canImport(MarketplaceKit)
			let (Distributor, Name) = if #available(iOS 17.4, *)
			{
				try await AppDistributor.current.distributorType
			}
			else
			{
				(AppDistributorType.NotAvailable, String())
			}
#else
			let (Distributor, Name) = (AppDistributorType.NotAvailable, String());
#endif

			DispatchQueue.main.async
			{
				CompletionHandler(Distributor, Name)
			}
		}
	}
	
	private static let log = Logger(subsystem: "com.epicgames.FortniteGame", category: "MarketplaceKitWrapper")

	public static func requestCTToken(_ completionHandler: @escaping (Bool, String) -> Void)
	{
		Task
		{
#if canImport(MarketplaceKit)
			
			let result : (Bool, String)
			
			if #available(iOS 26.0, *)
			{
				do 
				{
					// Retrieve a token for a possible purchase.
					let token = try await TransactionReporting.token(for: .coreTechnology)
					result = (true, token)
				} 
				catch let error as MarketplaceKitError 
				{
					log.error("MarketplaceKit error retrieving CT Token: \(error.localizedDescription, privacy: .public)")
					result = (false, error.localizedDescription)
				}
				catch
				{ 
					log.error("Unexpected error retrieving CT Token: \(error, privacy: .public)")
					result = (false, String(describing: error))
				}
			}
			else
			{
				result = (false, "IOS 26.0 not available")
			}
			
			DispatchQueue.main.async 
			{
				completionHandler(result.0, result.1)
			}
#else
			DispatchQueue.main.async 
			{
				completionHandler(false, "MarketplaceKit not imported")
			}
#endif
		}
	}
}

#if canImport(MarketplaceKit)
@available(iOS 17.4, *)
private extension AppDistributor
{
	var distributorType: (AppDistributorType, String)
	{
		switch self
		{
		case .appStore:					return (AppDistributorType.AppStore, String())
		case .testFlight:				return (AppDistributorType.TestFlight, String())
		case .marketplace(let Name):	return (AppDistributorType.Marketplace, Name)
		case .web:						return (AppDistributorType.Web, String())
		case .other:					return (AppDistributorType.Other, String())
		default:						return (AppDistributorType.Other, String())
		}
	}
}
#endif
