#ifndef DEEPSTREAMJETSONAPP_SOURCE_H
#define DEEPSTREAMJETSONAPP_SOURCE_H

#include <gst/gst.h>

// c --> camera source
// r --> rtsp source
// u --> udp source
// f --> file source

class Source {
private:
    char srcType = 'c';
    GstElement *src_elm = nullptr;
public:
    Source();
    ~Source();
};


#endif //DEEPSTREAMJETSONAPP_SOURCE_H
