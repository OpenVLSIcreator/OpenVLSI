// A project as one .zip file: written without compression, read with or without it.
const crcTable = Uint32Array.from({ length: 256 }, (_, n) => { for (let k = 0; k < 8; ++k) n = n & 1 ? 0xedb88320 ^ (n >>> 1) : n >>> 1; return n >>> 0; });
export const crc32 = (b) => { let c = ~0; for (let i = 0; i < b.length; ++i) c = crcTable[(c ^ b[i]) & 255] ^ (c >>> 8); return ~c >>> 0; };

export function zip(entries) {  // {name: Uint8Array}
  const parts = [], central = [];
  let at = 0;
  for (const [name, bytes] of Object.entries(entries)) {
    const n = new TextEncoder().encode(name), h = new DataView(new ArrayBuffer(30)), c = new DataView(new ArrayBuffer(46)), sum = crc32(bytes);
    h.setUint32(0, 0x04034b50, true); h.setUint16(4, 20, true); h.setUint16(6, 0x800, true); h.setUint32(14, sum, true); h.setUint32(18, bytes.length, true); h.setUint32(22, bytes.length, true); h.setUint16(26, n.length, true);
    c.setUint32(0, 0x02014b50, true); c.setUint16(4, 20, true); c.setUint16(6, 20, true); c.setUint16(8, 0x800, true); c.setUint32(16, sum, true); c.setUint32(20, bytes.length, true); c.setUint32(24, bytes.length, true); c.setUint16(28, n.length, true); c.setUint32(42, at, true);
    parts.push(h.buffer, n, bytes);
    central.push(c.buffer, n);
    at += 30 + n.length + bytes.length;
  }
  const size = central.reduce((s, p) => s + p.byteLength, 0), e = new DataView(new ArrayBuffer(22)), many = Object.keys(entries).length;
  e.setUint32(0, 0x06054b50, true); e.setUint16(8, many, true); e.setUint16(10, many, true); e.setUint32(12, size, true); e.setUint32(16, at, true);
  return new Blob([...parts, ...central, e.buffer], { type: 'application/zip' });
}

export async function unzip(buffer) {
  const v = new DataView(buffer), b = new Uint8Array(buffer), out = {};
  let end = b.length - 22;
  while (end >= 0 && v.getUint32(end, true) !== 0x06054b50) --end;
  if (end < 0) throw new Error('That is not a .zip file');
  for (let k = 0, at = v.getUint32(end + 16, true); k < v.getUint16(end + 10, true); ++k) {
    if (v.getUint32(at, true) !== 0x02014b50) throw new Error('That .zip file is damaged');
    const how = v.getUint16(at + 10, true), sum = v.getUint32(at + 16, true), packed = v.getUint32(at + 20, true), nameLen = v.getUint16(at + 28, true), local = v.getUint32(at + 42, true);
    const name = new TextDecoder().decode(b.subarray(at + 46, at + 46 + nameLen));
    const from = local + 30 + v.getUint16(local + 26, true) + v.getUint16(local + 28, true);
    let bytes = b.slice(from, from + packed);
    if (how === 8) bytes = new Uint8Array(await new Response(new Blob([bytes]).stream().pipeThrough(new DecompressionStream('deflate-raw'))).arrayBuffer());
    else if (how !== 0) throw new Error(`${name} is packed in a way browsers do not read`);
    if (crc32(bytes) !== sum) throw new Error(`${name} in that .zip file is damaged`);
    if (!name.endsWith('/') && !name.includes('..')) out[name] = bytes;
    at += 46 + nameLen + v.getUint16(at + 30, true) + v.getUint16(at + 32, true);
  }
  return out;
}
