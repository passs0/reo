#pragma once
#include "gpu_fresh_collector.h"
#include <cstdlib>
#include <cstdio>
#include <sstream>
#include <mutex>

namespace reo_gpu_fresh_observer {
inline std::unique_ptr<reo_gpu_catalog_capture::FreshCollector> collector;
inline std::once_flag configuration;
inline std::mutex captureMutex;
inline bool requested=false;
inline void configure() noexcept {
    const char* output=std::getenv("REO_GPU_FRESH_CAPTURE_DIR");
    if(!output || !*output)return;
    requested=true;
    try {
        const char* listing=std::getenv("REO_GPU_FRESH_IMAGE_LIST");
        if(!listing || !*listing)throw std::runtime_error("Missing exact fresh image listing");
        std::ifstream file(listing);if(!file)throw std::runtime_error("Cannot read fresh image listing");
        std::vector<reo_gpu_catalog_capture::Identity> images;std::string line;
        while(std::getline(file,line)) {
            if(line.empty())continue;
            std::istringstream fields(line);std::string digest,binding,entries,path;
            if(!std::getline(fields,digest,'\t') || !std::getline(fields,binding,'\t') ||
               !std::getline(fields,entries,'\t') || !std::getline(fields,path))
                throw std::runtime_error("Malformed fresh image listing");
            if(!path.empty() && path.back()=='\r')path.pop_back();
            reo_gpu_catalog_capture::Identity image;image.digest=digest;image.bindingId=std::stoull(binding,nullptr,0);
            std::ifstream raw(path,std::ios::binary);raw.read(reinterpret_cast<char*>(image.image.data()),image.image.size());
            if(raw.gcount()!=16384 || raw.peek()!=std::char_traits<char>::eof())
                throw std::runtime_error("Fresh image must contain exactly16KiB");
            std::istringstream pcs(entries);std::string pc;
            while(std::getline(pcs,pc,','))image.entries.push_back(uint32_t(std::stoul(pc,nullptr,0)));
            images.push_back(std::move(image));
        }
        collector=std::make_unique<reo_gpu_catalog_capture::FreshCollector>(output,std::move(images));
        std::fprintf(stderr,"[GPU-FRESH] bounded raw input capture enabled, no geometry replacement\n");
    } catch(const std::exception& error) {
        std::fprintf(stderr,"[GPU-FRESH] capture disabled: %s\n",error.what());
    }
}
inline void record(const uint8_t* code,const uint8_t* data,const void* state,size_t bytes,
                   uint32_t pc,uint32_t top,uint32_t itop) noexcept {
    std::call_once(configuration,configure);
    if(!requested)return;
    std::lock_guard<std::mutex> lock(captureMutex);
    if(!collector)return;
    try {
        collector->record(code,data,state,bytes,pc,top&1023u,itop&1023u,false);
    } catch(const std::exception& error) {
        std::fprintf(stderr,"[GPU-FRESH] capture stopped: %s\n",error.what());
        collector.reset();
    }
}
}
