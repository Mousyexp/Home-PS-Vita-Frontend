#pragma once
#include <string>
#include <vector>
namespace cocoon::pairing {
bool save(const std::string&,const std::string&);
#ifdef __vita__
bool start(std::vector<unsigned char>&,int&);
int tick(const std::string&);
void stop();
#endif
}
