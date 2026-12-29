// SPDX-License-Identifier: GPL-2.0-or-later
#import "MobileQualitySettings.h"
#import "SingleSampleMSL.h"
#include <assert.h>

static void settings(void) {
    NSString *suite=NSUUID.UUID.UUIDString;
    NSUserDefaults *defaults=[[NSUserDefaults alloc] initWithSuiteName:suite];
    unsetenv("GOW3_NO_MSAA");
    for (unsigned i=0;i<G3EffectCount;++i) unsetenv(g3EffectKeys[i]);
    assert(g3LaunchQuality().singleSample && g3MobileQuality(defaults).singleSample);
    [defaults setInteger:540 forKey:@"G3ScenePreset"];
    for (unsigned i=0;i<G3EffectCount;++i) {
        NSString *key=@(g3EffectKeys[i]);
        bool enabled=i==G3Shadows || i==G3SSAO || i==G3ReduceTextures;
        assert(g3LaunchQuality().enabled[i]==enabled && g3MobileQuality(defaults).enabled[i]==enabled);
        setenv(g3EffectKeys[i],"0",1);
        assert(!g3MobileQuality(defaults).enabled[i]);
        [defaults setBool:YES forKey:key];
        assert(g3MobileQuality(defaults).enabled[i]);
        assert(!g3LaunchQuality().enabled[i]);
        unsetenv(g3EffectKeys[i]);
        [defaults setBool:NO forKey:key];
        G3PlayQuality q=g3MobileQuality(defaults);
        for (unsigned j=0;j<G3EffectCount;++j)
            assert(q.enabled[j]==(j!=i && (j==G3Shadows || j==G3SSAO || j==G3ReduceTextures)));
        // Defaults may coalesce an equal @NO and @0 on successive writes.
        [defaults removeObjectForKey:key];
        [defaults setObject:@0 forKey:key];
        assert(g3MobileQuality(defaults).enabled[i]==enabled);
        setenv(g3EffectKeys[i],"1",1);
        assert(g3LaunchQuality().enabled[i] && g3MobileQuality(defaults).enabled[i]);
        unsetenv(g3EffectKeys[i]);
        [defaults removeObjectForKey:key];
    }
    for (id bad in @[@YES,@"1",@1.5,@4]) {
        [defaults setObject:bad forKey:G3SamplesKey];
        assert(g3MobileQuality(defaults).singleSample);
    }
    [defaults setInteger:1 forKey:G3SamplesKey];
    setenv("GOW3_NO_MSAA","0",1);
    assert(g3MobileQuality(defaults).singleSample);
    assert(!g3LaunchQuality().singleSample);
    setenv("GOW3_NO_MSAA","1",1);
    [defaults setInteger:2 forKey:G3SamplesKey];
    assert(!g3MobileQuality(defaults).singleSample);
    [defaults setBool:NO forKey:@(g3EffectKeys[G3Shadows])];
    [defaults setBool:NO forKey:@(g3EffectKeys[G3ReduceTextures])];
    g3ResetMobileQuality(defaults);
    assert(g3MobileQuality(defaults).singleSample);
    unsetenv("GOW3_NO_MSAA");
    assert(g3LaunchQuality().singleSample && g3MobileQuality(defaults).singleSample);
    for (unsigned i=0;i<G3EffectCount;++i)
        assert(g3MobileQuality(defaults).enabled[i]==(i==G3Shadows || i==G3SSAO || i==G3ReduceTextures));
    assert([defaults integerForKey:@"G3ScenePreset"]==540);
    [defaults removePersistentDomainForName:suite];
}

static void focus(void) {
    float data[20]={1,2,3,4,-1,-2,-3,5,1,6};
    float saved[20];
    memcpy(saved,data,sizeof(data));
    assert(!g3DisableFocus(data,64));
    assert(!memcmp(saved,data,sizeof(data)));
    assert(g3DisableFocus(data,sizeof(data)));
    for (unsigned i=0;i<20;++i)
        assert(data[i]==((i<2 || (i>=4 && i<8)) ? 0 : saved[i]));
    memcpy(data,saved,sizeof(data));
    data[4]=saved[4]=2;
    assert(!g3DisableFocus(data,sizeof(data)));
    assert(!memcmp(saved,data,sizeof(data)));
}

static void samples(void) {
    NSString *input=@"texture2d_ms<float> fs_img4 [[texture(4)]]; "
        "v = fs_img4.read(uint2(p.x, p.y), gl_SampleID % uint(fs_img4.get_num_samples())).bgra;";
    NSString *result=@"texture2d<float, access::read> fs_img4 [[texture(4)]]; "
        "v = fs_img4.read(uint2(p.x, p.y), 0u).bgra;";
    assert([g3SingleSampleMSL(input) isEqual:result]);
    NSString *zero=[input stringByReplacingOccurrencesOfString:@"gl_SampleID" withString:@"0u"];
    assert([g3SingleSampleMSL(zero) isEqual:result]);
    for (NSString *index in @[@"1u", @"_205"]) {
        NSString *loop=[input stringByReplacingOccurrencesOfString:@"gl_SampleID" withString:index];
        loop=[loop stringByReplacingOccurrencesOfString:@"v = " withString:@"v = max(x, "];
        NSString *expected=[result stringByReplacingOccurrencesOfString:@"v = " withString:@"v = max(x, "];
        assert([g3SingleSampleMSL(loop) isEqual:expected]);
    }
    assert(!g3SingleSampleMSL([input stringByReplacingOccurrencesOfString:@"fs_img4.get" withString:@"fs_img3.get"]));
    assert(!g3SingleSampleMSL([input stringByReplacingOccurrencesOfString:@"gl_SampleID" withString:@"2u"]));
    assert(g3SingleSampleMSL(result)==result);
    assert(!g3SingleSampleMSL([input stringByAppendingString:@" x = fs_img4.read(p, 1u);"]));
    assert(!g3SingleSampleMSL(@"texture2d_ms<int> fs_img0 [[texture(0)]];"));
}

int main(void) {
    @autoreleasepool {
        settings();
        focus();
        samples();
    }
}
