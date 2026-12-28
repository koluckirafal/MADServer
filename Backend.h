#ifndef _BACKEND_H
#define _BACKEND_H

#include <memory>
#include <string>
#include <vector>

#include "EventQueue.h"

class Backend
{
  private:
    class Impl_;
    Impl_ *p_impl_;
    class Callbacks_;
    Callbacks_ *server_cb_;

  public:
    Backend(EventQueue &queue);
    ~Backend();
    void SetGameVar(const std::string key, std::string value);
    void SetGameVar(const std::string key, float value);
    void SetGameVar(const std::string key, int value);
    std::string GetGameVar(const std::string key, std::string init_value);
    int GetGameVar(const std::string key, int init_value);
    float GetGameVar(const std::string key, float init_value);
    unsigned long LoadConfigFile(std::string config_path);
    unsigned long SaveConfigFile(std::string config_path);
    bool InitNetworking(void);
    /*
    --unsigned long RunConsoleString(char *pStr);   // internal?
    --unsigned long GetConsoleVar(char *pName, HCONSOLEVAR *hVar, char *pDefaultVal);
    --unsigned long GetVarValueFloat(HCONSOLEVAR hVar, float *val); // unused?
    --unsigned long GetVarValueString(HCONSOLEVAR hVar, char *pStr, DDWORD maxLen);
    unsigned long SendToServerShell(char *pInfo);
    char AddResources(char **pResources, DDWORD nResources);
    struct FileEntry_t* GetFileList(char *pDirName);
    void FreeFileList(struct FileEntry_t *pList);
    char StartWorld(StartGameRequest *pRequest);
    */
    int	 GetNumClients();
    /*
    char GetClientName(int index, char *pName, int maxChars);
    char GetClientInfo(int index, ClientInfo* pInfo);
    */
    bool BootClient(unsigned long client_id);
    int GetErrorCode();
    std::string GetErrorString();
    bool Update(bool non_active);
    /*
    std::vector<NetworkService> Backend::GetServiceList();
    bool Backend::SelectService(NetworkServiceHandle service_handle);
    */
    bool UpdateSessionName(const std::string name);
    /*
    char HostGame(NetHost* pHostInfo);
    char GetTcpIpAddress(char* sAddress, DDWORD dwBufferSize, unsigned short &hostPort);
    unsigned long SendTo(const void *pData, DDWORD len, const char *sAddr, DDWORD port);
    */
};

#endif // _BACKEND_H
