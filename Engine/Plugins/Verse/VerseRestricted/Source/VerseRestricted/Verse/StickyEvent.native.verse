# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Concurrency }
using { /Verse.org/Native }

#----------------------------------------------------------------------------------------
# A *persistent* event state allowing a simple mechanism to coordinate between concurrent
# tasks:
#   - several tasks wait on the event
#   - another task sets the event signal state and resumes any waiting tasks
# See `event` for a version of an event that is designed to be successively signaled
# and stateless.
@cpp_name("verse::sticky_event")
@predicts_compatible
sticky_event<native><public>(t:type) := class(event(t)):

  # Returns true if the event is in a signaled state. [There will also be no `Await()`
  # calls pending since they are only suspended when not in a signaled state.]
  #
  # Call `Signal()` to set the signaled state and `ClearSignal()` to clear it.
  #
  # Note: The signal state may be cleared while in the middle of a call to `Signal()`
  #   as `Await()` tasks are being resumed.
  IsSignaled<native><public>()<reads><decides>:void

  # Clears the signaled state if it is set. Once the signaled state is clear any new
  # calls to `Await()` will suspend/block until the event is signaled again.
  # If the event is already not in a signaled state then do nothing.
  #
  # Note: This can be called while in the middle of a call to `Signal()` in a resuming
  #   `Await()` task so that new calls to `Await()` will suspend.
  ClearSignal<native><public>()<writes>:void

  # Suspends/blocks the current task until this event is signaled by having another
  # task call `Signal()`. If this event is already in a signaled state then this
  # coroutine completes immediately.
  Await<native><override>()<suspends>:t

  # Sets this event's signaled state and then concurrently (simultaneously within the
  # call) resumes the tasks of any Await() calls that were suspended until the
  # signaling of this event.

  # The Await() calls' tasks are resumed in the order that they were made and each
  # task will do as much atomic work as it can until it encounters a block/yield in
  # the form of a call to a coroutine/async call whereupon it will cooperatively
  # transfer control to the next Await() task until all the tasks are resumed.
  #
  # If this is called while the signaled state is already set or while in the middle of
  # of a `Signal()` call resuming suspended Await() tasks, it asserts.
  #
  # Call `ClearSignal()` to clear the signaled state and allow calls to `Await()`
  # suspend until signaled again rather than return immediately.
  #
  # The resumed Await() tasks can have more calls to `Await()` in the middle of
  # this call to `Signal()` before they yield. Any such new Await() calls will return
  # immediately() if this event is still in a signaled state. If it is desired to have
  # new Await() calls to suspend until the next signal then a call to `ClearSignal()`
  # must be made in one or more resumed tasks before any new calls to Await() are
  # made (or use the `event` instead).
  Signal<native><override>(:t):void

sticky_event<public>() := sticky_event(void)
