// Copyright Epic Games, Inc. All Rights Reserved.

import Foundation
import StoreKit

@objcMembers class StoreKit2 : NSObject
{
	static func testRefund(_ transactionId: UInt64, inScene: UIWindowScene)
	{
		Task
		{
			let status = try await Transaction.beginRefundRequest(for: transactionId, in:inScene)
			print("Refund status: \(status)")
		}
	}
}

