// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dnacalib/Command.h"
#include "dnacalib/Defs.h"
#include "dnacalib/types/Aliases.h"

namespace dnac {

class DNACalibDNAReader;

/**
    @brief CommandSequence is used to run a sequence of commands on the same DNA.
    @note
        Commands will be run in the order in which they were added to the sequence.
    @note
        CommandSequence holds pointers to commands, but does not own them.
*/
class DNACAPI_TYPE CommandSequence : public Command {
public:
    DNACAPI_MEMBER explicit CommandSequence(MemoryResource* memRes = nullptr);

    DNACAPI_MEMBER ~CommandSequence();

    CommandSequence(const CommandSequence&) = delete;
    CommandSequence& operator=(const CommandSequence&) = delete;

    DNACAPI_MEMBER CommandSequence(CommandSequence&&);
    DNACAPI_MEMBER CommandSequence& operator=(CommandSequence&&);

    DNACAPI_MEMBER void run(DNACalibDNAReader* output) override;

    /**
        @brief Method for adding a command to a sequence of commands to run.
        @param command
            The command to add.
    */
    DNACAPI_MEMBER void add(Command* command);

    /**
        @brief Method for adding multiple commands to a sequence of commands to run.
        @param commands
            The commands to add.
    */
    DNACAPI_MEMBER void add(ArrayView<Command> commands);

    template<class... Commands>
    void add(Commands... commands) {
        static_assert(sizeof...(commands) > 0, "At least one command must be passed.");
        Command* commandList[] = {commands...};
        for (auto cmd : commandList) {
            add(cmd);
        }
    }

    /**
        @brief Method for removing a command from the sequence of commands to run.
        @param command
            The command to remove.
    */
    DNACAPI_MEMBER void remove(Command* command);

    /**
        @brief Method for removing an array of commands from the sequence of commands to run.
        @param commands
            The commands to remove.
    */
    DNACAPI_MEMBER void remove(ArrayView<Command> commands);

    template<class... Commands>
    void remove(Commands... commands) {
        static_assert(sizeof...(commands) > 0, "At least one command must be passed.");
        Command* commandList[] = {commands...};
        for (auto cmd : commandList) {
            remove(cmd);
        }
    }

    /**
        @brief Method for checking if the provided command is part of the command sequence.
        @param command
            The command to check.
    */
    DNACAPI_MEMBER bool contains(Command* command) const;

    /**
        @brief Number of commands in command sequence.
    */
    DNACAPI_MEMBER std::size_t size() const;

private:
    class Impl;
    ScopedPtr<Impl> pImpl;
};

}  // namespace dnac
