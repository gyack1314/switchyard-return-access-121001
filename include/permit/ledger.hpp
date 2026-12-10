#pragma once

namespace permit {

// Entry point for the stateful permit ledger. Arguments exclude the program name
// and the leading "ledger" subcommand.
int run_ledger(int argc, char** argv);

}  // namespace permit
