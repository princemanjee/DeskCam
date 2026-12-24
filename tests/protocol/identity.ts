// Who is at the other end? The check of docs/protocol.md, "The identity check", on the two answers of the
// tailscale command. Anything that is missing or not understood is a refusal.

/** One sample: what the command answered for one connection. */
export interface Case {
  /** The other end of the TCP connection, as the socket gives it. */
  remote: string;
  /** `tailscale status --json` */
  status: any;
  /** `tailscale whois --json --proto tcp <remote>`; null when the command failed. */
  whois: any;
}

/** User ids are 64 bit numbers, and JavaScript's are not: keep the digits as text. */
export function parse(json: string): Case {
  const exact = (_: string, value: unknown, context: { source?: string }) =>
    typeof value === "number" ? context.source : value;
  return JSON.parse(json, exact as (key: string, value: unknown) => unknown);
}

const isId = (id: unknown) => typeof id === "string" && /^[1-9][0-9]*$/.test(id);
const isText = (text: unknown) => typeof text === "string" && text !== "";
const isEmptyList = (list: unknown) => list === undefined || list === null || (Array.isArray(list) && list.length === 0);

/** "allow id=... name=..." or "refuse <reason>" */
export function identify({ remote, status, whois }: Case): string {
  const me = status?.Self;
  if (status?.BackendState !== "Running" || !isText(me?.ID) || !isId(me?.UserID)) return "refuse tailscale-off\n";
  if (!isEmptyList(me.Tags)) return "refuse self-tagged\n";

  const node = whois?.Node;
  const address = remote.slice(0, remote.lastIndexOf(":"));
  if (!isText(node?.StableID) || !isId(node.User) || !isId(whois.UserProfile?.ID)) return "refuse unknown\n";
  if (!Array.isArray(node.Addresses) || !node.Addresses.includes(`${address}/32`)) return "refuse unknown\n";
  if (node.StableID === me.ID) return "refuse this-machine\n";
  if (!isEmptyList(node.Tags)) return "refuse tagged\n";
  if (node.Sharer !== undefined && node.Sharer !== "0") return "refuse shared\n";
  if (node.User !== me.UserID || whois.UserProfile.ID !== me.UserID) return "refuse other-user\n";
  return `allow id=${node.StableID} name=${node.ComputedName ?? ""}\n`;
}
