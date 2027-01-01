#include "net/scraper.hpp"
#include "net/picojson.h"
#include <cassert>
#include <iostream>
namespace cocoon {
#include "net/iidb.inc"
}
int main(){
    using namespace cocoon;
    Json doc;ScrapedMetadata m;
    assert(picojson::parse(doc,R"({"match":{"status":"matched","parent":{"name":"Launch Test","developer":"Demo","publisher":null,"year":2001}}})").empty());
    assert(matched(doc,m) && m.title=="Launch Test" && m.developer=="Demo" && m.publisher.empty() && m.release_year=="2001");
    assert(picojson::parse(doc,R"({"match":{"status":"needs_choice","parent":{"name":"Wrong"}}})").empty());
    assert(!matched(doc,m));
    assert(!matched(Json(),m));
    std::cout<<"iiDB matched, ambiguous and null fixtures passed\n";
}
