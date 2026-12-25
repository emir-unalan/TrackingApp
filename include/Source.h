#ifndef DEEPSTREAMJETSONAPP_SOURCE_H
#define DEEPSTREAMJETSONAPP_SOURCE_H

#include <string>
#include <gst/gst.h>

// c --> camera source
// r --> rtsp source
// u --> udp source
// f --> file source

class Source {
private:
    char srcType = 'c';
    GstElement *src_elm = nullptr;
    std::string filePath;
    void setImpl() {};

    template<typename T, typename... Rest>
    void setImpl(const gchar* name, T value, Rest... rest) {
        g_object_set(G_OBJECT(src_elm), name, value, nullptr);
        setImpl(rest...);
    }

public:
    Source(char type, const char* srcName);
    ~Source();
    Source(const Source&) = delete;
    Source& operator=(const Source&) = delete;
    operator GstElement*() const;
    char type() const { return srcType; }
    template<typename... Args>
    void setConf(Args... args) {
        setImpl(args...);
    }


};


#endif //DEEPSTREAMJETSONAPP_SOURCE_H
