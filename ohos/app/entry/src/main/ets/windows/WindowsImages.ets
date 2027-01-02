// pntsetup lists index, edition, name, language, architecture, build and installation type.
export function professionalEdition(text: string, preferredCulture: string): string {
  let first = '';
  for (const line of text.split(/\r?\n/)) {
    const fields = line.split('\t');
    if (fields.length >= 7 && /^[1-9]\d*$/.test(fields[0]) && fields[1] === 'Professional' &&
        fields[4] === '12' && fields[6] === 'Client' && Number(fields[5]) >= 22000) {
      if (fields[3].toLowerCase() === preferredCulture) return fields[0];
      if (!first) first = fields[0];
    }
  }
  return first;
}
