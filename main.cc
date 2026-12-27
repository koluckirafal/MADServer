#include <csignal>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <unistd.h>

#include "Frontend.h"
#include "Logger.h"
#include "build.h"
#include "consts.h"

void usage(std::string progname)
{
    std::clog << "Usage: " << progname << " [-e] [-c config] [-v]" << std::endl;
    std::clog << "\t-e\t\tStop server after all players leave the game" << std::endl;
    std::clog << "\t-c config\tLoad config file (default: " << DEFAULT_CONFIG_FILE << ")" << std::endl;
    std::clog << "\t-v\t\tPrint the version and quit" << std::endl;
}

Frontend *g_frontend = NULL;

extern "C" void handle_sigint(int sig)
{
    if (g_frontend != NULL)
    {
        LOG_INFO << "Ctrl+C caught. Stopping the server.";
        g_frontend->Stop();
    }
}

int main(int argc, char *argv[])
{
    bool only_print_version = false;
    std::string config_path = DEFAULT_CONFIG_FILE;

    int c;
    while ((c = getopt(argc, argv, "c:v")) != -1)
    {
        switch (c)
        {
        case 'c':
            config_path = std::string(optarg);
            break;
        case 'v':
            only_print_version = true;
            break;
        default:
            usage(argv[0]);
            return EXIT_FAILURE;
        }
    }

    LOG_INFO << "MADServer " << BUILD_REVISION;
    LOG_INFO << "Copyright (c) 2025, BluRaf / Team Zlomformatyk";
    if (only_print_version)
        return 0;

    try
    {
        g_frontend = new Frontend(config_path);
    }
    catch (const std::exception &e)
    {
        LOG_FATAL << "Exception in Frontend constructor: " << e.what();
        return 1;
    }

    std::signal(SIGINT, handle_sigint);

    try
    {
        g_frontend->Loop();
    }
    catch (const std::exception &e)
    {
        LOG_FATAL << "Exception in Frontend loop: " << e.what();
        return 1;
    }
    
    std::signal(SIGINT, SIG_DFL);
    delete g_frontend;
    g_frontend = NULL;

    return 0;
}
