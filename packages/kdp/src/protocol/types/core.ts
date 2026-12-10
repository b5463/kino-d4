// KDP wire types: targets and the error envelope. Import through ../types.

export type CamId = 'cam1' | 'cam2' | 'cam3' | 'cam4';
/**
 * Everything on the body that carries its own firmware image.
 *
 * `c6` is the radio coprocessor on the Guition carrier. It was added because
 * the D4 has a sixth image and `FW_QUERY` could not name it: a C6 running an
 * out-of-date hosted-slave image is a second thing that can be stale in the
 * field, and a version model that cannot report it cannot diagnose it.
 *
 * Additive. `ALL_TARGETS` gains a member; nothing that reads a specific target
 * changes. A device that has no C6, or has one it cannot reach, reports the
 * target with an empty `version` — see FwQueryResponse.
 */
export type TargetId = CamId | 'p4' | 'c6';

export const CAM_IDS: CamId[] = ['cam1', 'cam2', 'cam3', 'cam4'];
export const ALL_TARGETS: TargetId[] = ['cam1', 'cam2', 'cam3', 'cam4', 'p4', 'c6'];

export interface ProtocolError {
  code: string;
  message: string;
}
