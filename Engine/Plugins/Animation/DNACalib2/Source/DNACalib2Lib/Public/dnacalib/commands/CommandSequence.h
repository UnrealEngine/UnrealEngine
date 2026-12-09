// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dnacalib/Command.h"
#include "dnacalib/Defs.h"
#include "dnacalib/types/Aliases.h"

namespace dnac2 {

class DNACalibDNAReader;

/**
    @brief CommandSequence is used to run a sequence of commands on the same DNA.
    @note
        Commands will be run in the order in which they were added to the sequence.
    @note
        CommandSequence holds pointers to commands, but does not own them.
*/
class DNAC2API_TYPE CommandSequence : public Command {
public:
    DNAC2API_MEMBER explicit CommandSequence(MemoryResource* memRes = nullptr);

    DNAC2API_MEMBER ~CommandSequence();

    CommandSequence(const CommandSequence&) = delete;
    CommandSequence& operator=(const CommandSequence&) = delete;

    DNAC2API_MEMBER CommandSequence(CommandSequence&&);
    DNAC2API_MEMBER CommandSequence& operator=(CommandSequence&&);

    DNAC2API_MEMBER void run(DNACalibDNAReader* output) override;

    /**
        @brief Method for adding a command to a sequence of commands to run.
        @param command
            The command to add.
    */
    DNAC2API_MEMBER void add(Command* command);

    /**
        @brief Method for adding multiple commands to a sequence of commands to run.
        @param commands
            The commands to add.
    */
    DNAC2API_MEMBER void add(ArrayView<Command> commands);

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
    DNAC2API_MEMBER void remove(Command* command);

    /**
        @brief Method for removing an array of commands from the sequence of commands to run.
        @param commands
            The commands to remove.
    */
    DNAC2API_MEMBER void remove(ArrayView<Command> commands);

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
    DNAC2API_MEMBER bool contains(Command* command) const;

    /**
        @brief Number of commands in command sequence.
    */
    DNAC2API_MEMBER std::size_t size() const;

private:
    class Impl;
    ScopedPtr<Impl> pImpl;
};

}  // namespace dnac2
