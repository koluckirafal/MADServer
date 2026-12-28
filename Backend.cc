#include <cstring>
#include <dlfcn.h>
#include <errno.h>
#include <iostream>
#include <memory>
#include <netinet/in.h>
#include <stdexcept>
#include <string>
#include <vector>

#include "Backend.h"
#include "EventQueue.h"
#include "Logger.h"
#include "consts.h"
#include "server_interface.h"
#include "utils.h"

// clang-format off
DGUID GAMEGUID = {/* 87EEDE80-0ED4-11D2-BA96-006008904776 */
                  0x87eede80, 0xed4, 0x11d2, {0xba, 0x96, 0x0, 0x60, 0x8, 0x90, 0x47, 0x76}};
// clang-format on

#define THROW_DYNLOADEXCEPTION(err_desc)                                                                               \
    {                                                                                                                  \
        std::string dyn_error = std::string(err_desc) + ": " + std::string(dlerror());                                 \
        LOG_FATAL << dyn_error;                                                                                        \
        throw std::runtime_error(dyn_error);                                                                           \
    }

std::string createserver_errors[] = {
    "CreateServer OK",
    "Server has already been instanced",
    "Different server version",
    "Server initialization error",
    "Server couldn't load de_msg.dll",
    "Unknown server error",
};

// Server callbacks
class Backend::Callbacks_ : public ServerAppHandler
{
  private:
    EventQueue &queue_;

  public:
    Callbacks_(EventQueue &queue) : queue_(queue)
    {
    }

    virtual ~Callbacks_()
    {
    }

    DRESULT ShellMessageFn(char *pInfo)
    {
        if (pInfo == 0)
            return LT_ERROR;

        queue_.push(Event::MakeShell(std::string(pInfo)));

        return LT_OK;
    }

    DRESULT ConsoleOutputFn(char *pMsg)
    {
        if (pMsg == 0)
            return LT_ERROR;

        LOG_INFO << "server.dll: " << pMsg;

        return LT_OK;
    }

    DRESULT OutOfMemory()
    {
        LOG_FATAL << "server.dll: Memory exhausted, exiting immediately!";
        exit(ENOMEM); // Exception handling would use more memory, just drop everything

        return LT_ERROR;
    }

    DRESULT ProcessPacket(char *pData, DDWORD dataLen, DBYTE senderAddr[4], D_WORD senderPort)
    {
        if (pData == 0)
            return LT_ERROR;

        // Copy packet contents to vector
        std::vector<unsigned char> vec;
        vec.reserve(dataLen);
        for (DDWORD i = 0; i < dataLen; ++i)
            vec.push_back(static_cast<unsigned char>(pData[i]));

        // Prepare sockaddr_in
        struct sockaddr_in sender;
        std::memset(&sender, 0, sizeof(sender));

        sender.sin_family = AF_INET;
        sender.sin_port = htons(senderPort); // convert to network byte order

        // Copy IPv4 octets
        unsigned char *a = reinterpret_cast<unsigned char *>(&sender.sin_addr.s_addr);
        a[0] = senderAddr[0];
        a[1] = senderAddr[1];
        a[2] = senderAddr[2];
        a[3] = senderAddr[3];

        // Push event to the queue
        queue_.push(Event::MakePacket(vec, sender));

        return LT_OK;
    }
};

// Implementation - contains platform-specific server.dll interfacing
class Backend::Impl_
{
  private:
    void *server_dll_;
    CreateServerFn CreateServer_;
    DeleteServerFn DeleteServer_;
    ServerInterface *server_mgr_;

  public:
    Impl_()
    {
        // Load server.dll and import server functions
        server_dll_ = dlopen("./server.dll", RTLD_LAZY);
        if (server_dll_ == 0)
        {
            THROW_DYNLOADEXCEPTION("dlopen(server.dll)");
        }

        LOG_DEBUG << "server.dll at " << server_dll_;

        CreateServer_ = (CreateServerFn)(dlsym(server_dll_, "CreateServer"));
        if (CreateServer_ == 0)
        {
            THROW_DYNLOADEXCEPTION("dlsym(CreateServer)");
        }

        DeleteServer_ = (DeleteServerFn)(dlsym(server_dll_, "DeleteServer"));
        if (DeleteServer_ == 0)
        {
            THROW_DYNLOADEXCEPTION("dlsym(DeleteServer)");
        }

        // Create the server instance
        SI_CREATESTATUS status = CreateServer_(SI_VERSION, GAMEGUID, &server_mgr_);
        if (status != SI_OK)
        {
            if (dlclose(server_dll_) != 0)
            {
                THROW_DYNLOADEXCEPTION("dlclose(server.dll)");
            }
            throw std::runtime_error(
                createserver_errors[status > SI_CANTLOADRESOURCEMODULE ? SI_CANTLOADRESOURCEMODULE + 1 : status]);
        }

        LOG_DEBUG << "server_mgr_ at " << server_mgr_;
    };

    ~Impl_()
    {
        LOG_DEBUG << "Backend::~Impl_";
        DeleteServer_();
        server_mgr_ = 0;

        int status = 0;
        if (server_dll_ != 0)
            status = dlclose(server_dll_);
        if (status != 0)
        {
            THROW_DYNLOADEXCEPTION("dlclose(server.dll)");
        }
    };

    ServerInterface &GetServerManager()
    {
        if (server_mgr_ == 0)
        {
            const std::string err = "Server manager not initialized";
            LOG_FATAL << err;
            throw std::runtime_error(err);
        }

        return *server_mgr_;
    };
};

Backend::Backend(EventQueue &queue)
{
    // Create server implementation
    try
    {
        p_impl_ = new Impl_();
    }
    catch (const std::exception &e)
    {
        LOG_FATAL << "Exception in server init: " << e.what();
        throw std::runtime_error("Failed to init backend");
    }

    // Create callbacks
    server_cb_ = new Callbacks_(queue);

    // Set callbacks
    p_impl_->GetServerManager().SetAppHandler(server_cb_);
}

Backend::~Backend()
{
    LOG_DEBUG << "~Backend";
    // Destroy server implementation first,
    // because server.dll will use callback to announce its departure
    delete p_impl_;
    delete server_cb_;
}

void Backend::SetGameVar(const std::string key, std::string value)
{
    std::string command = "\"+" + key + "\" \"" + value + "\"";
    p_impl_->GetServerManager().RunConsoleString((char *)command.c_str());
}

void Backend::SetGameVar(const std::string key, float value)
{
    SetGameVar(key, FloatToString(value));
}

void Backend::SetGameVar(const std::string key, int value)
{
    SetGameVar(key, IntToString(value));
}

std::string Backend::GetGameVar(const std::string key, std::string init_value)
{
    HCONSOLEVAR var_handle;
    std::string value;

    value = init_value;

    const char *raw_key = key.c_str();
    char raw_value[MAX_STRING_SIZE + 1];
    memset(raw_value, '\0', MAX_STRING_SIZE);
    strncpy(raw_value, value.c_str(), MAX_STRING_SIZE - 1);

    // LOG_DEBUG << "server.dll::GetConsoleVar(\"" << key << "\", \"" << value << "\");";
    if (p_impl_->GetServerManager().GetConsoleVar((char *)raw_key, &var_handle, raw_value) == 0)
    {
        // LOG_DEBUG << "server.dll::GetVarValueString(" << value << ", " << STRINGIZE(MAX_STRING_SIZE) << ");";
        if (p_impl_->GetServerManager().GetVarValueString(var_handle, raw_value, MAX_STRING_SIZE) == 0)
        {
            value = raw_value;
        }
        else
        {
            LOG_DEBUG << "Variable exists, but couldn't get value?";
        }
    }
    else
    {
        SetGameVar(key, value);
    }

    LOG_DEBUG << "GetGameVar: " + key + " = " + value;
    return value;
}

int Backend::GetGameVar(const std::string key, int init_value)
{
    std::string value;

    value = IntToString(init_value);

    value = GetGameVar(key, value);

    return StringToInt(value);
}

float Backend::GetGameVar(const std::string key, float init_value)
{
    std::string value;

    value = FloatToString(init_value);

    value = GetGameVar(key, value);

    return StringToFloat(value);
}

// TODO: Wrap all ServerInterface functions in Backend class

unsigned long Backend::LoadConfigFile(std::string config_path)
{
    return p_impl_->GetServerManager().LoadConfigFile((char *)(config_path.c_str()));
}

unsigned long Backend::SaveConfigFile(std::string config_path)
{
    return p_impl_->GetServerManager().SaveConfigFile((char *)(config_path.c_str()));
}

bool Backend::InitNetworking(void)
{
    return p_impl_->GetServerManager().InitNetworking(NULL, 0) != DFALSE;
}
/*
unsigned long Backend::SendToServerShell(char *pInfo)
{
    return p_impl_->GetServerManager().
}

char Backend::AddResources(char **pResources, DDWORD nResources)
{
    return p_impl_->GetServerManager().
}

// TODO(Frontend): use this function to get all files with .dat extension (names w/o ext == level name)
std::vector<FileEntry> Backend::GetFileList(std::string dir_name)
{
    std::vector<FileEntry> files;
    struct FileEntry_t* list_head = p_impl_->GetServerManager().GetFileList((char *)(dir_name.c_str()));
    if (list_head == NULL)
    {
        return files;
    }
    
    FileEntry* list_cursor = list_head;

    // Iterate over list and copy entries to vector
    do
    {
        FileEntry entry;
        entry.type = list_cursor->m_Type;
        entry.base_filename = std::string(list_cursor->m_pBaseFilename);
        entry.full_filename = std::string(list_cursor->m_pFullFilename);

        list_cursor = list_cursor->m_pNext;
    }
    while (list_cursor != NULL);
    
    if (p_impl_->GetServerManager().FreeFileList(list_head) != 0)
    {
        // TODO: FreeFileList exception: couldn't free file list from server.dll
    }
    
    return files;
}

char Backend::StartWorld(StartGameRequest *pRequest)
{
    return p_impl_->GetServerManager().
}
*/
int Backend::GetNumClients()
{
    return p_impl_->GetServerManager().GetNumClients();
}
/*
char Backend::GetClientName(int index, char *pName, int maxChars)
{
    return p_impl_->GetServerManager().
}

char Backend::GetClientInfo(int index, ClientInfo* pInfo)
{
    return p_impl_->GetServerManager().
}
*/
bool Backend::BootClient(unsigned long client_id)
{
    return p_impl_->GetServerManager().BootClient((DDWORD)client_id) != DFALSE;
}

int Backend::GetErrorCode()
{
    return p_impl_->GetServerManager().GetErrorCode();
}

std::string Backend::GetErrorString()
{
    std::vector<char> buffer(1024, '\0');
    // TODO: enforce vector size no larger than INT_MAX;
    
    p_impl_->GetServerManager().GetErrorString(&buffer[0], buffer.size());
    
    return std::string(&buffer[0]);
}

bool Backend::Update(bool non_active)
{
    long flags = 0;
    flags |= (non_active ? UPDATEFLAG_NONACTIVE : 0);
    return p_impl_->GetServerManager().Update(flags) != DFALSE;
}

/*
std::vector<NetworkService> Backend::GetServiceList()
{
    std::vector<NetworkService> net_services;
    NetService *list_cursor, *list_head = NULL;

    if (p_impl_->GetServerManager().GetServiceList(list_head) == false)
    {
        return net_services;
    }
    if (list_head == NULL)
    {
        // TODO: GetServiceList exception: returned true, yet pointer not filled?
        return net_services;
    }
    
    // Iterate over list and copy entries to vector
    for (list_cursor = list_head; list_cursor != NULL; list_cursor = list_cursor->m_pNext)
    {
        NetService* service_ptr = list_cursor;
        
        NetworkService service;
        service.name = std::string(service_ptr->m_sName);
        service.handle = service_ptr->m_handle;
        service.flags = service_ptr->m_dwFlags;
        service.guid = service_ptr->m_guidService;
    }
    
    if (p_impl_->GetServerManager().FreeServiceList(pListHead) != 0)
    {
        // TODO: FreeServiceList exception: couldn't free service list from server.dll
    }
    
    return net_services;
}

bool Backend::SelectService(NetworkServiceHandle service_handle)
{
    return p_impl_->GetServerManager().SelectService((HNETSERVICE)service_handle) != DFALSE;
}
*/
bool Backend::UpdateSessionName(const std::string name)
{
    return p_impl_->GetServerManager().UpdateSessionName((const char *)(name.c_str())) != DFALSE;
}
/*
char Backend::HostGame(NetHost* pHostInfo)
{
    return p_impl_->GetServerManager().HostGame(pHostInfo !=) != DFALSE;
}

char Backend::GetTcpIpAddress(char* sAddress, DDWORD dwBufferSize, unsigned short &hostPort)
{
    return p_impl_->GetServerManager().
}

unsigned long Backend::SendTo(const void *pData, DDWORD len, const char *sAddr, DDWORD port)
{
    return p_impl_->GetServerManager().
}
*/
