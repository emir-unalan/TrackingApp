
CUDA_VER?=12.6
ifeq ($(CUDA_VER),)
  $(error "CUDA_VER is not set")
endif

DS_ROOT:=/opt/nvidia/deepstream/deepstream-7.1
CXX:=g++

SRCS:= nvdsparsebbox_yolo11.cpp
TARGET_LIB:= libnvdsinfer_custom_impl_yolo11.so

INCS:= -I$(DS_ROOT)/sources/includes \
       -I/usr/local/cuda-$(CUDA_VER)/include

LIBS:= -L$(DS_ROOT)/lib -lnvds_infer_server -lnvdsgst_meta -lnvds_meta \
       -L/usr/local/cuda-$(CUDA_VER)/lib64 -lcudart

CXXFLAGS:= -Wall -std=c++17 -shared -fPIC $(INCS)

PKGS:= glib-2.0
CFLAGS+=$(shell pkg-config --cflags $(PKGS))
LIBS+=$(shell pkg-config --libs $(PKGS))

all: $(TARGET_LIB)

$(TARGET_LIB): $(SRCS)
	$(CXX) -o $@ $(SRCS) $(CXXFLAGS) $(LIBS)

clean:
	rm -rf $(TARGET_LIB)