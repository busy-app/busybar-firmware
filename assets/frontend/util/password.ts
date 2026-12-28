export function getPasswordRules () {
  return `required: digit; allowed: digit; minlength: ${PASSWORD_MIN_LENGTH}; maxlength: ${PASSWORD_MAX_LENGTH};`;
}

export function getPasswordMask () {
  return '#'.repeat(PASSWORD_MAX_LENGTH);
}
