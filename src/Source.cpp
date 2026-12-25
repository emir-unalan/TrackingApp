
#include "Source.h"
#include <iostream>

// c --> camera source
// r --> rtsp source
// u --> udp source
// f --> file source

Source::Source(char type, const char* srcName) : srcType(type) {
    switch (srcType) {
        case 'c':
            src_elm = gst_element_factory_make("nvarguscamerasrc", srcName);
            break;
        case 'f':
            src_elm = gst_element_factory_make("filesrc", srcName);
            break;
        case 'r':
            src_elm = gst_element_factory_make("rtspsrc", srcName);
            break;
        case 'u':
            src_elm = gst_element_factory_make("udpsrc", srcName);
            break;
        default:
            break;
    }

    if (!src_elm) {
        std::cerr<<"Source element could not be created."<<std::endl;
        return;
    }

    // Keep our own reference; the pipeline takes a separate one in gst_bin_add.
    gst_object_ref_sink(src_elm);

    std::cout<<"Source element created."<<std::endl;
}

Source::operator GstElement*() const {
    return src_elm;
}


Source::~Source() {
    std::cout << "Destroyed" << std::endl;
    if (src_elm) gst_object_unref(src_elm);
}