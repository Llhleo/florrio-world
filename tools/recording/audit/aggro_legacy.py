"""Narrow compatibility with the private branch’s frozen 2026-11-30 recording reader."""
from tools.recording.analyze import decoded_frames
from tools.recording.entities import read_tags
from tools.recording.protocol import DecodeError, Reader
from tools.recording.versions import LEGACY as NOV30

# Upstream protocol/builds/b7216fcf.json; later formats use a different bit.
NOV30_EXTENDED_FLAG = 16


def nov30_frames(events):
    for frame in decoded_frames(events, build=NOV30):
        if 'recordedBuildHash' in frame:
            if (frame['recordedBuildHash'] != NOV30.build_hash or
                    frame.get('recordedResourceBuildHash') != NOV30.build_hash):
                raise DecodeError('Ant-Hell audit requires the November 30 client and resources')
        if 'world' in frame and frame.get('buildHash') != NOV30.build_hash:
            raise DecodeError('Ant-Hell audit requires a November 30 world snapshot')
        yield frame


def following_header(data, offset):
    """Check the next header in an already bounded entity block, not its body."""
    reader = Reader(data, offset)
    handle = reader.number('I')
    result = {'offset': offset, 'handle': handle}
    if not handle:
        if reader.offset != len(data):
            raise DecodeError('entity terminator is not at the end of the bounded block')
        return result
    result['header'] = reader.number('B')
    flags = result['header'] ^ NOV30.header_xor
    result['flags'] = flags
    known = (NOV30.full_flag | NOV30.arriving_flag | NOV30.skip_components_flag |
             NOV30.component_bitmask_flag | NOV30_EXTENDED_FLAG)
    if flags & ~known or (flags & NOV30.full_flag and flags & NOV30.skip_components_flag):
        raise DecodeError('known full layout has no following record boundary')
    if not flags & NOV30.skip_components_flag:
        if flags & NOV30.component_bitmask_flag:
            result['componentMask'] = reader.number('I') & 0x3fffffff
        else:
            result['components'] = read_tags(reader, 30)
        if flags & NOV30.full_flag and not (result.get('componentMask') or result.get('components')):
            raise DecodeError('following full record has no components')
    if not flags & NOV30.full_flag:
        # A sparse header must at least have its first field tag or terminator.
        reader.varuint()
    return result
