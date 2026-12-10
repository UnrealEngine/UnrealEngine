# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Concurrency }
using { /Verse.org/Native }

# Name mangled to avoid collision with creator code despite epic_internal SOL-7898
@cpp_name("verse::event_base_intrnl")
@predicts_compatible
event_base_intrnl<native><epic_internal> := class{}

@doc("A *recurring*, successively signaled parametric `event` with a `payload` allowing a {
      }simple mechanism to coordinate between concurrent tasks.")
@cpp_name("verse::event")
@predicts_compatible
event<native><public>(t:type) := class(event_base_intrnl, signalable(t), awaitable(t), @available{MinUploadedAtFNVersion:=4300} listenable(t)):

    @doc("Suspends the current task until another task calls `Signal`.\n{
         }If called during another invocation of `Signal`, the the task will still suspend {
         }and resume during the next call to `Signal`.")
    Await<native><override>()<suspends>:t

    @doc("Concurrently resumes the tasks that were suspended by `Await` calls before this {
         }call to `Signal`.\n{
         }\n{
         }Tasks are resumed in the order they were suspended. Each task will perform as {
         }much work as it can until it encounters a blocking call, whereupon it will {
         }transfer control to the next suspended task.")
    Signal<native><override>(Val:t):void

    @available{MinUploadedAtFNVersion:=4300}
    @doc("Registers `Callback` to be invoked each time `Signal` is called.\n{
         }Call `Cancel` on the returned `cancelable` to unregister `Callback`.")
    Subscribe<native><override>(Callback(:t):void)<transacts>:cancelable

@doc("A *recurring*, successively signaled event allowing a simple mechanism to coordinate {
     }between concurrent tasks.")
event<public>() := event(tuple())


# Name mangled to avoid collision with creator code despite epic_internal SOL-7898.
# This type should be deleted and use event instead once we get event API changes complete
@cpp_name("verse::subscribable_event_intrnl")
@predicts_compatible
subscribable_event_intrnl<native><epic_internal>(t:type) := class(event(t), listenable(t)):
 
     @doc("Registers `Callback` to be invoked each time `Signal` is called.\n{
          }Call `Cancel` on the returned `cancelable` to unregister `Callback`.")
     Subscribe<native><override>(Callback(:t):void)<transacts>:cancelable

     Signal<native><override>(Val:t)<predicts>:void

subscribable_event_intrnl<epic_internal>() := subscribable_event_intrnl(tuple())


@cpp_name("verse::event_subscription")
event_subscription<native><internal> := class(cancelable):
     Cancel<override><native>()<transacts>:void
     
     var InternalEvent<internal><native>:?event_base_intrnl
