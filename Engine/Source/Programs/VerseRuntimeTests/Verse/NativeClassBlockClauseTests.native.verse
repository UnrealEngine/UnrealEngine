# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

class_with_do_clause<native> := class:
    block{CoroUtils.LogEvent("class_with_do_clause")}

MakeClassWithDoClause<native>()<transacts>:class_with_do_clause

TestMakeClassWithDoClause<native_callable>()<transacts><decides>:void=
    CoroUtils.Reset()
    MakeClassWithDoClause()
    CoroUtils.GetEventLogString() = "class_with_do_clause"
