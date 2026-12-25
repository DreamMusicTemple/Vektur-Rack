// AUv3 instrument: MIDI -> VORTEX-VA -> output, on the same engine as the app.
#import "VekturSynthAudioUnit.h"

#import <AVFoundation/AVFoundation.h>

#include <algorithm>
#include <vector>

#include "vektur/vektur.h"

namespace {
struct Kernel {  // everything the render block touches; no Objective-C messaging
    vk_engine *vk = nullptr;
    uint32_t synth = 0;
    std::vector<float> scratch[2];
    __unsafe_unretained AUHostMusicalContextBlock musical = nil;
    __unsafe_unretained AUHostTransportStateBlock transport = nil;
};
}  // namespace

@implementation VekturSynthAudioUnit {
    Kernel _kernel;
    AUAudioUnitBus *_outputBus;
    AUAudioUnitBusArray *_outputBusses;
    AUParameterTree *_tree;
    AUHostMusicalContextBlock _musicalHold;
    AUHostTransportStateBlock _transportHold;
}

- (instancetype)initWithComponentDescription:(AudioComponentDescription)description
                                     options:(AudioComponentInstantiationOptions)options
                                       error:(NSError **)error {
    self = [super initWithComponentDescription:description options:options error:error];
    if (!self) return nil;
    vk_engine *vk = vk_create();
    _kernel.vk = vk;
    const uint32_t midi = vk_add(vk, "io.midi-in"), synth = vk_add(vk, "inst.vortex"), out = vk_add(vk, "io.audio-out");
    vk_connect(vk, midi, 0, synth, 0, nullptr);
    vk_connect(vk, synth, 0, out, 0, nullptr);
    _kernel.synth = synth;

    AVAudioFormat *format = [[AVAudioFormat alloc] initStandardFormatWithSampleRate:48000 channels:2];
    _outputBus = [[AUAudioUnitBus alloc] initWithFormat:format error:error];
    if (!_outputBus) return nil;
    _outputBusses = [[AUAudioUnitBusArray alloc] initWithAudioUnit:self busType:AUAudioUnitBusTypeOutput busses:@[ _outputBus ]];
    self.maximumFramesToRender = 4096;

    NSMutableArray<AUParameterNode *> *params = [NSMutableArray array];
    for (int32_t i = 0; i < vk_param_count(vk, synth); ++i) {
        vk_param_info p;
        if (!vk_param_at(vk, synth, i, &p)) continue;
        AudioUnitParameterOptions flags = kAudioUnitParameterFlag_IsReadable | kAudioUnitParameterFlag_IsWritable;
        if (p.curve == VK_LOG) flags |= kAudioUnitParameterFlag_DisplayLogarithmic;
        // The permanent parameter id is the address, so host automation survives updates.
        AUParameter *a = [AUParameterTree createParameterWithIdentifier:[NSString stringWithFormat:@"p%d", p.id]
                                                                   name:@(p.name)
                                                                address:(AUParameterAddress)p.id
                                                                    min:p.min
                                                                    max:p.max
                                                                   unit:kAudioUnitParameterUnit_Generic
                                                               unitName:nil
                                                                  flags:flags
                                                           valueStrings:nil
                                                    dependentParameters:nil];
        a.value = p.def;
        [params addObject:a];
    }
    _tree = [AUParameterTree createTreeWithChildren:params];
    _tree.implementorValueObserver = ^(AUParameter *param, AUValue value) {
        vk_set_param(vk, synth, (int32_t)param.address, value);
    };
    _tree.implementorValueProvider = ^AUValue(AUParameter *param) {
        return vk_get_param(vk, synth, (int32_t)param.address);
    };
    return self;
}

- (void)dealloc {
    if (_kernel.vk) vk_destroy(_kernel.vk);
}

- (AUAudioUnitBusArray *)outputBusses { return _outputBusses; }
- (AUParameterTree *)parameterTree { return _tree; }

- (BOOL)allocateRenderResourcesAndReturnError:(NSError **)error {
    if (![super allocateRenderResourcesAndReturnError:error]) return NO;
    for (auto &s : _kernel.scratch) s.assign(self.maximumFramesToRender, 0.f);
    _musicalHold = self.musicalContextBlock;
    _transportHold = self.transportStateBlock;
    _kernel.musical = _musicalHold;
    _kernel.transport = _transportHold;
    vk_stop(_kernel.vk);
    vk_prepare(_kernel.vk, _outputBus.format.sampleRate);
    vk_start(_kernel.vk);
    return YES;
}

- (void)deallocateRenderResources {
    vk_stop(_kernel.vk);
    _kernel.musical = nil;
    _kernel.transport = nil;
    [super deallocateRenderResources];
}

- (NSTimeInterval)latency {
    return vk_latency(_kernel.vk) / _outputBus.format.sampleRate;
}

- (NSDictionary<NSString *, id> *)fullState {
    NSMutableDictionary *state = [([super fullState] ?: @{}) mutableCopy];
    NSMutableDictionary *values = [NSMutableDictionary dictionary];
    for (AUParameter *p in _tree.allParameters)
        values[@(p.address).stringValue] = @(vk_get_param(_kernel.vk, _kernel.synth, (int32_t)p.address));
    state[@"vekturVersion"] = @1;
    state[@"vekturParams"] = values;
    return state;
}

- (void)setFullState:(NSDictionary<NSString *, id> *)state {
    [super setFullState:state];
    NSDictionary *values = state[@"vekturParams"];
    if (![values isKindOfClass:NSDictionary.class]) return;
    for (AUParameter *p in _tree.allParameters) {
        NSNumber *v = values[@(p.address).stringValue];
        if ([v isKindOfClass:NSNumber.class]) p.value = v.floatValue;
    }
}

- (AUInternalRenderBlock)internalRenderBlock {
    Kernel *k = &_kernel;
    return ^AUAudioUnitStatus(AudioUnitRenderActionFlags *flags, const AudioTimeStamp *time, AVAudioFrameCount frames,
                              NSInteger bus, AudioBufferList *output, const AURenderEvent *events,
                              AURenderPullInputBlock pull) {
        if (output->mNumberBuffers < 2) return kAudioUnitErr_FormatNotSupported;
        if (frames > k->scratch[0].size()) return kAudioUnitErr_TooManyFramesToProcess;
        float *out[2];
        for (int c = 0; c < 2; ++c) {
            if (!output->mBuffers[c].mData) output->mBuffers[c].mData = k->scratch[c].data();
            output->mBuffers[c].mDataByteSize = frames * sizeof(float);
            out[c] = static_cast<float *>(output->mBuffers[c].mData);
        }

        double tempo = 120, beat = 0;
        AUHostTransportStateFlags state = 0;
        if (k->musical) k->musical(&tempo, nullptr, nullptr, &beat, nullptr, nullptr);
        if (k->transport) k->transport(&state, nullptr, nullptr, nullptr);
        vk_host_transport(k->vk, (state & AUHostTransportStateMoving) != 0, tempo, beat);

        const auto start = static_cast<AUEventSampleTime>(time->mSampleTime);
        for (const AURenderEvent *e = events; e; e = e->head.next) {
            const auto at = static_cast<int32_t>(
                std::clamp<AUEventSampleTime>(e->head.eventSampleTime - start, 0, static_cast<AUEventSampleTime>(frames) - 1));
            switch (e->head.eventType) {
                case AURenderEventParameter:
                case AURenderEventParameterRamp: {
                    // Ramps jump to their target; every parameter is smoothed in the device.
                    vk_param_info info;
                    for (int32_t i = 0; vk_param_at(k->vk, k->synth, i, &info); ++i)
                        if (info.id == static_cast<int32_t>(e->parameter.parameterAddress))
                            vk_host_param(k->vk, k->synth, i, e->parameter.value, at);
                    break;
                }
                case AURenderEventMIDI: {
                    const auto &m = e->MIDI;
                    vk_host_midi(k->vk, m.data[0], m.length > 1 ? m.data[1] : 0, m.length > 2 ? m.data[2] : 0, at);
                    break;
                }
                default: break;
            }
        }
        vk_render(k->vk, nullptr, out, static_cast<int32_t>(frames));
        return noErr;
    };
}

@end

@implementation VekturSynthViewController {
    AUAudioUnit *_unit;
    UIStackView *_stack;
}

- (AUAudioUnit *)createAudioUnitWithComponentDescription:(AudioComponentDescription)desc error:(NSError **)error {
    _unit = [[VekturSynthAudioUnit alloc] initWithComponentDescription:desc options:0 error:error];
    dispatch_async(dispatch_get_main_queue(), ^{ if (self.isViewLoaded) [self buildControls]; });
    return _unit;
}

- (void)viewDidLoad {
    [super viewDidLoad];
    self.preferredContentSize = CGSizeMake(480, 420);
    self.view.backgroundColor = UIColor.systemBackgroundColor;
    UIScrollView *scroll = [UIScrollView new];
    _stack = [UIStackView new];
    _stack.axis = UILayoutConstraintAxisVertical;
    _stack.spacing = 8;
    scroll.translatesAutoresizingMaskIntoConstraints = _stack.translatesAutoresizingMaskIntoConstraints = NO;
    [self.view addSubview:scroll];
    [scroll addSubview:_stack];
    UILayoutGuide *safe = self.view.safeAreaLayoutGuide, *content = scroll.contentLayoutGuide;
    [NSLayoutConstraint activateConstraints:@[
        [scroll.topAnchor constraintEqualToAnchor:safe.topAnchor], [scroll.bottomAnchor constraintEqualToAnchor:safe.bottomAnchor],
        [scroll.leadingAnchor constraintEqualToAnchor:safe.leadingAnchor constant:16],
        [scroll.trailingAnchor constraintEqualToAnchor:safe.trailingAnchor constant:-16],
        [_stack.topAnchor constraintEqualToAnchor:content.topAnchor constant:16], [_stack.bottomAnchor constraintEqualToAnchor:content.bottomAnchor],
        [_stack.leadingAnchor constraintEqualToAnchor:content.leadingAnchor], [_stack.trailingAnchor constraintEqualToAnchor:content.trailingAnchor],
        [_stack.widthAnchor constraintEqualToAnchor:scroll.frameLayoutGuide.widthAnchor],
    ]];
    [self buildControls];
}

- (void)buildControls {
    if (!_unit || _stack.arrangedSubviews.count) return;
    for (AUParameter *p in _unit.parameterTree.allParameters) {
        UILabel *label = [UILabel new];
        label.text = p.displayName;
        UISlider *slider = [UISlider new];
        slider.accessibilityLabel = p.displayName;
        const BOOL isLog = (p.flags & kAudioUnitParameterFlag_DisplayLogarithmic) != 0;
        const float lo = p.minValue, hi = p.maxValue;
        slider.value = isLog ? log(p.value / lo) / log(hi / lo) : (p.value - lo) / (hi - lo);
        [slider addAction:[UIAction actionWithHandler:^(UIAction *action) {
            const float x = ((UISlider *)action.sender).value;
            p.value = isLog ? lo * pow(hi / lo, x) : lo + x * (hi - lo);
        }] forControlEvents:UIControlEventValueChanged];
        [_stack addArrangedSubview:label];
        [_stack addArrangedSubview:slider];
    }
}

@end
