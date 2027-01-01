#pragma once

namespace gh2
{
    // GHClassic --controls: the launcher's Controls page (launcher/) asks this
    // what is plugged in, what each plays and what is held, and has it bind,
    // so it sees and writes what the game does. No window; over stdin and
    // stdout, until stdin closes. Returns the exit code.
    int runControlsPipe();
}
