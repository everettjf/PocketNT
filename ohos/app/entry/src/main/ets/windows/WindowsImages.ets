// pntsetup lists index, edition, name, language, architecture, build and installation type.
export function professionalEdition(text: string): string {
  for (const line of text.split(/\r?\n/)) {
    const fields = line.split('\t');
    if (fields.length >= 7 && /^[1-9]\d*$/.test(fields[0]) && fields[1] === 'Professional' &&
        fields[4] === '12' && fields[6] === 'Client' && Number(fields[5]) >= 22000) {
      return fields[0];
    }
  }
  return '';
}
