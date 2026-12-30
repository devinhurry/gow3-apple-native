// SPDX-License-Identifier: GPL-2.0-or-later
// Two mappings of the same isolated backing. Use the Play VM generation,
// snapshot and writeback implementations, including their real locks.
#define runtime_memory_metal_snapshot snapshotImpl
#define runtime_memory_metal_compute_stage stageImpl
#include "../src/runtime_memory.c"
#undef runtime_memory_metal_snapshot
#undef runtime_memory_metal_compute_stage
#include <assert.h>

int32_t *runtime_errno(void) { abort(); }
uintptr_t runtime_lookup(const RuntimeExport *table,size_t count,const char *name) {
    (void)table; (void)count; (void)name; abort();
}
_Noreturn void gow3_ios_stop(const char *reason) { fprintf(stderr,"%s\n",reason); abort(); }
void gow3_ios_post_stop(const char *reason) { fprintf(stderr,"%s\n",reason); abort(); }

static void mapPair(uint8_t **primary,uint8_t **alias,size_t bytes) {
    char file[]="compute-XXXXXX";
    int fd=mkstemp(file);
    assert(fd>=0 && !unlink(file) && !ftruncate(fd,bytes));
    *primary=mmap(NULL,bytes,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);
    *alias=mmap(NULL,bytes,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);
    assert(*primary!=MAP_FAILED && *alias!=MAP_FAILED);
    uintptr_t a=(uintptr_t)*primary,b=(uintptr_t)*alias;
    write_lock();
    assert(!vma_count);
    pool_fd=fd;
    assert(!vma_insert(0,(Vma){a,a+bytes,KIND_DIRECT,3,0,0}));
    assert(!vma_insert(b>a,(Vma){b,b+bytes,KIND_DIRECT,3,0,0}));
    write_unlock();
}

void computeMemory(uint8_t **primary,uint8_t **alias) {
    mapPair(primary,alias,512*1024);
}

void dropDmaMapping(uintptr_t address) {
    write_lock();
    size_t index=vma_index(address);
    assert(index<vma_count && vmas[index].start<=address && address<vmas[index].end);
    Vma v=vmas[index];
    assert(!munmap((void *)v.start,v.end-v.start));
    vma_erase(index,1);
    write_unlock();
}

void computeInvalidate(void) {
    write_lock();
    write_unlock();
}

// Count only completed reads at the actual VM boundary.
unsigned computeBytes,computeCalls;
int runtime_memory_metal_snapshot(uintptr_t address,void *out,uint64_t bytes) {
    if (!snapshotImpl(address,out,bytes)) return 0;
    computeBytes+=bytes;
    computeCalls++;
    return 1;
}
int runtime_memory_metal_compute_stage(const G3StageRead *reads,unsigned count,uint64_t generation) {
    if (!stageImpl(reads,count,generation)) return 0;
    for (unsigned i=0;i<count;i++) computeBytes+=reads[i].bytes;
    computeCalls++;
    return 1;
}

#ifdef G3_COMPUTE_VM_TEST
int main(void) {
    const size_t length=G3ComputeReadBytes;
    uint8_t *a,*b,*out=malloc(length+1);
    assert(out);
    mapPair(&a,&b,length);
    memset(a,0x75,length);
    a[length-1]=0x23;
    uint64_t gen=runtime_memory_metal_generation();
    G3StageRead reads[]={{(uintptr_t)a,out,length},{(uintptr_t)b+length-1,out+length,1}};
    // A second window crosses the lock budget by exactly one byte.
    assert(stageImpl(reads,2,gen) && !memcmp(out,a,length) && out[length]==0x23);
    assert(!stageImpl(reads,0,gen) && !stageImpl(NULL,1,gen));
    assert(!stageImpl(reads,G3ComputeReadLimit+1,gen));
    out[0]=0xaa;
    reads[0].bytes=length+1;
    assert(!stageImpl(reads,1,gen) && out[0]==0xaa);
    reads[0].bytes=0;
    assert(!stageImpl(reads,1,gen));
    reads[0].bytes=2;
    reads[0].address=UINTPTR_MAX;
    assert(!stageImpl(reads,1,gen));
    reads[0].address=1;
    assert(!stageImpl(reads,1,gen));
    reads[0].address=(uintptr_t)a;
    assert(!stageImpl(reads,1,gen|1));
    write_lock();
    vma_erase(vma_index((uintptr_t)a),1);
    write_unlock();
    assert(!stageImpl(reads,2,gen) && out[0]==0xaa);
    gen=runtime_memory_metal_generation();
    assert(!stageImpl(reads,2,gen) && out[0]==0xaa);
    reads[0].address=(uintptr_t)b;
    runtime_disabled_optimizations=1;
    assert(stageImpl(reads,2,gen) && out[0]==0x75);
    free(out);
    return 0;
}
#endif
