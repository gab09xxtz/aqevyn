export class AqevynError extends Error {
  constructor(message, options = {}) {
    super(message, options);
    this.name = "AqevynError";
  }
}

export class AqevynApiError extends AqevynError {
  constructor(message, { status, code, details } = {}) {
    super(message);
    this.name = "AqevynApiError";
    this.status = status;
    this.code = code;
    this.details = details;
  }
}
