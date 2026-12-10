// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.


#include "ScopedTransaction.h"
#include "ScopedTransactionProvider.h"

#if WITH_EDITOR

FScopedTransaction::FScopedTransaction(const FText& SessionName, const bool bShouldActuallyTransact )
{
	Construct( TEXT(""), SessionName, NULL, bShouldActuallyTransact);
}

FScopedTransaction::FScopedTransaction(const TCHAR* TransactionContext, const FText& SessionName, UObject* PrimaryObject, const bool bShouldActuallyTransact)
{
	Construct( TransactionContext, SessionName, PrimaryObject, bShouldActuallyTransact);
}

void FScopedTransaction::Construct (const TCHAR* TransactionContext, const FText& SessionName, UObject* PrimaryObject, const bool bShouldActuallyTransact)
{
	Index = -1;
	if( bShouldActuallyTransact )
	{
		if( IScopedTransactionProvider* Provider = GetScopedTransactionProvider() )
		{
			Index = Provider->BeginTransaction( TransactionContext, SessionName, PrimaryObject );
		}
	}
}

FScopedTransaction::~FScopedTransaction()
{
	if ( IsOutstanding() )
	{
		if( IScopedTransactionProvider* Provider = GetScopedTransactionProvider() )
		{
			Provider->EndTransaction();
		}
	}
}

/**
 * Cancels the transaction.  Reentrant.
 */
void FScopedTransaction::Cancel()
{
	if ( IsOutstanding() )
	{
		if( IScopedTransactionProvider* Provider = GetScopedTransactionProvider() )
		{
			Provider->CancelTransaction( Index );
		}
		Index = -1;
	}
}

/**
 * @return	true if the transaction is still outstanding (that is, has not been cancelled).
 */
bool FScopedTransaction::IsOutstanding() const
{
	return Index >= 0;
}

#endif // WITH_EDITOR
