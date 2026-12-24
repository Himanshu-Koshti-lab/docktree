#pragma once

#include <QStringList>

// The commands that need no display: status, watch, --help and --version.
// True when the arguments name one, or something the app doesn't know.
bool isCommand(const QStringList &arguments);
int runCli(int argc, char *argv[]);
