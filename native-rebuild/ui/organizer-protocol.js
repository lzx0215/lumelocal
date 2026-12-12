export const ORGANIZER_PRESETS = ['applications', 'folders', 'images', 'documents', 'videos', 'audio', 'archives', 'code'];
export const ORGANIZER_MAX_COLLECTIONS = 64;
export const ORGANIZER_MAX_RULES = 64;
export const ORGANIZER_MAX_RULE_EXTENSIONS = 64;
export const ORGANIZER_MAX_TITLE_LENGTH = 80;

const UUID_RE = /^[\da-f]{8}(?:-[\da-f]{4}){3}-[\da-f]{12}$/i;
const EXT_RE = /^\.[a-z0-9_+-]{1,31}$/;

export const validUuid = value => typeof value === 'string' && value.length === 36 && UUID_RE.test(value);
export const validOrganizerId = value => value === 'default' || validUuid(value);
export const validTitle = value => typeof value === 'string' && value.trim().length > 0 && [...value.trim()].length <= ORGANIZER_MAX_TITLE_LENGTH;
export const validExtension = value => typeof value === 'string' && EXT_RE.test(value);

const exactKeys = (value, required, optional = []) =>
  !!value && typeof value === 'object' && !Array.isArray(value) &&
  required.every(key => Object.hasOwn(value, key)) &&
  Object.keys(value).every(key => required.includes(key) || optional.includes(key));

export function normalizeExtension(raw) {
  if (typeof raw !== 'string') return null;
  const trimmed = raw.trim().toLowerCase();
  if (!trimmed) return null;
  const withDot = trimmed.startsWith('.') ? trimmed : `.${trimmed}`;
  return EXT_RE.test(withDot) ? withDot : null;
}

export function parseExtensionList(text) {
  if (typeof text !== 'string') return { extensions: [], invalid: [] };
  const parts = text.split(/[\s,，;；]+/).filter(Boolean);
  const extensions = [];
  const invalid = [];
  const seen = new Set();
  for (const part of parts) {
    const norm = normalizeExtension(part);
    if (!norm) invalid.push(part);
    else if (!seen.has(norm)) {
      seen.add(norm);
      extensions.push(norm);
    }
  }
  return { extensions, invalid };
}

function validRuleFields(presets, extensions) {
  if (!Array.isArray(presets) || !Array.isArray(extensions)) return false;
  if (extensions.length > ORGANIZER_MAX_RULE_EXTENSIONS) return false;
  if (presets.length === 0 && extensions.length === 0) return false;
  const seenPresets = new Set();
  for (const preset of presets) {
    if (!ORGANIZER_PRESETS.includes(preset) || seenPresets.has(preset)) return false;
    seenPresets.add(preset);
  }
  const seenExts = new Set();
  for (const ext of extensions) {
    if (!validExtension(ext) || seenExts.has(ext)) return false;
    seenExts.add(ext);
  }
  return true;
}

function validItemIds(ids, allowEmpty) {
  if (!Array.isArray(ids)) return false;
  if (!allowEmpty && ids.length === 0) return false;
  const seen = new Set();
  for (const id of ids) {
    if (!validUuid(id) || seen.has(id)) return false;
    seen.add(id);
  }
  return true;
}

export function validOrganizerCommand(action, fields = {}) {
  switch (action) {
    case 'add-rule':
      return exactKeys(fields, ['name', 'presets', 'extensions'], ['collectionId', 'targetMode']) &&
        validTitle(fields.name) &&
        (!Object.hasOwn(fields, 'collectionId') || fields.collectionId === '' || validOrganizerId(fields.collectionId)) &&
        (!Object.hasOwn(fields, 'targetMode') || ['standalone', 'tab'].includes(fields.targetMode)) &&
        validRuleFields(fields.presets, fields.extensions);
    case 'detach-tab':
    case 'show-collection':
    case 'open-folder':
    case 'collect-references':
      return exactKeys(fields, ['collectionId']) && validOrganizerId(fields.collectionId);
    case 'update-rule':
      return exactKeys(fields, ['id', 'name', 'collectionId', 'enabled', 'presets', 'extensions']) &&
        validUuid(fields.id) &&
        validTitle(fields.name) &&
        validOrganizerId(fields.collectionId) &&
        typeof fields.enabled === 'boolean' &&
        validRuleFields(fields.presets, fields.extensions);
    case 'toggle-rule':
      return exactKeys(fields, ['id', 'enabled']) && validUuid(fields.id) && typeof fields.enabled === 'boolean';
    case 'move-rule':
      return exactKeys(fields, ['id', 'direction']) && validUuid(fields.id) && ['up', 'down'].includes(fields.direction);
    case 'delete-rule':
      return exactKeys(fields, ['id']) && validUuid(fields.id);
    case 'create-collection':
      return exactKeys(fields, ['title', 'itemIds']) && validTitle(fields.title) && validItemIds(fields.itemIds, true);
    case 'move-items':
      return exactKeys(fields, ['targetCollectionId', 'itemIds']) &&
        validOrganizerId(fields.targetCollectionId) &&
        validItemIds(fields.itemIds, false);
    default:
      return false;
  }
}

export function validOrganizerRules(rules, collectionIds) {
  if (!Array.isArray(rules) || rules.length > ORGANIZER_MAX_RULES) return false;
  const ids = new Set();
  for (const rule of rules) {
    if (!exactKeys(rule, ['id', 'name', 'collectionId', 'enabled', 'presets', 'extensions']) ||
      !validUuid(rule.id) || ids.has(rule.id) ||
      typeof rule.name !== 'string' || rule.name.length === 0 || [...rule.name].length > ORGANIZER_MAX_TITLE_LENGTH ||
      !validOrganizerId(rule.collectionId) || !collectionIds.has(rule.collectionId) ||
      typeof rule.enabled !== 'boolean' ||
      !validRuleFields(rule.presets, rule.extensions)) return false;
    ids.add(rule.id);
  }
  return true;
}

export function validOrganizerItems(items, collectionIds) {
  if (!Array.isArray(items)) return false;
  const ids = new Set();
  for (const item of items) {
    if (!exactKeys(item, ['id', 'name', 'kind', 'collectionId', 'pinned'], ['managed']) ||
      !validUuid(item.id) || ids.has(item.id) ||
      typeof item.name !== 'string' || item.name.length === 0 ||
      !['file', 'folder', 'shortcut'].includes(item.kind) ||
      (Object.hasOwn(item,'managed') && typeof item.managed!=='boolean') ||
      !(item.collectionId==='' && item.managed===false || validOrganizerId(item.collectionId) && collectionIds.has(item.collectionId)) ||
      typeof item.pinned !== 'boolean') return false;
    ids.add(item.id);
  }
  return true;
}
