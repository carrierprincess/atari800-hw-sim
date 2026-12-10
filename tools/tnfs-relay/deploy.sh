#!/bin/sh
# Deploy the read-only TNFS relay as an AWS Lambda behind the site's CloudFront distribution,
# at /tnfs/*. Safe to run again: it updates what already exists.
#
#   AWS_PROFILE=... DIST_ID=<cloudfront distribution id> tools/tnfs-relay/deploy.sh
#
# Creates (if missing): an execution role, the function (reserved concurrency 5), a function URL
# that only CloudFront may call (origin access control), a cache policy keyed on the query
# string, and the /tnfs/* cache behavior.
set -eu
: "${DIST_ID:?set DIST_ID to the CloudFront distribution id}"
REGION=${REGION:-us-west-2}
FN=${FN:-fujibench-tnfs-relay}
ROLE=${ROLE:-fujibench-tnfs-relay}
HERE=$(cd "$(dirname "$0")" && pwd)
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
aws() { command aws --region "$REGION" "$@"; }

ACCOUNT=$(aws sts get-caller-identity --query Account --output text)

# 1. Execution role (logs only).
if ! aws iam get-role --role-name "$ROLE" >/dev/null 2>&1; then
    aws iam create-role --role-name "$ROLE" --assume-role-policy-document \
        '{"Version":"2012-10-17","Statement":[{"Effect":"Allow","Principal":{"Service":"lambda.amazonaws.com"},"Action":"sts:AssumeRole"}]}' >/dev/null
    aws iam attach-role-policy --role-name "$ROLE" \
        --policy-arn arn:aws:iam::aws:policy/service-role/AWSLambdaBasicExecutionRole
    sleep 10   # let the role propagate
fi
ROLE_ARN=$(aws iam get-role --role-name "$ROLE" --query Role.Arn --output text)

# 2. Function code.
(cd "$HERE" && zip -q "$TMP/relay.zip" tnfs_relay.py)
if aws lambda get-function --function-name "$FN" >/dev/null 2>&1; then
    aws lambda update-function-code --function-name "$FN" --zip-file "fileb://$TMP/relay.zip" >/dev/null
else
    aws lambda create-function --function-name "$FN" --runtime python3.12 --handler tnfs_relay.lambda_handler \
        --role "$ROLE_ARN" --timeout 30 --memory-size 256 --architectures arm64 \
        --zip-file "fileb://$TMP/relay.zip" >/dev/null
    aws lambda wait function-active-v2 --function-name "$FN"
fi
aws lambda put-function-concurrency --function-name "$FN" --reserved-concurrent-executions 5 >/dev/null

# 3. Function URL, callable only by this distribution.
if ! aws lambda get-function-url-config --function-name "$FN" >/dev/null 2>&1; then
    aws lambda create-function-url-config --function-name "$FN" --auth-type AWS_IAM >/dev/null
fi
URL_HOST=$(aws lambda get-function-url-config --function-name "$FN" --query FunctionUrl --output text | sed 's|https://||; s|/$||')
DIST_ARN="arn:aws:cloudfront::$ACCOUNT:distribution/$DIST_ID"
aws lambda add-permission --function-name "$FN" --statement-id cloudfront-url \
    --action lambda:InvokeFunctionUrl --principal cloudfront.amazonaws.com --source-arn "$DIST_ARN" \
    --function-url-auth-type AWS_IAM >/dev/null 2>&1 || true
aws lambda add-permission --function-name "$FN" --statement-id cloudfront-invoke \
    --action lambda:InvokeFunction --principal cloudfront.amazonaws.com --source-arn "$DIST_ARN" \
    >/dev/null 2>&1 || true

# 4. Origin access control and cache policy.
OAC=$(aws cloudfront list-origin-access-controls --query "OriginAccessControlList.Items[?Name=='$FN'].Id | [0]" --output text)
if [ "$OAC" = "None" ] || [ -z "$OAC" ]; then
    OAC=$(aws cloudfront create-origin-access-control --origin-access-control-config \
        "Name=$FN,SigningProtocol=sigv4,SigningBehavior=always,OriginAccessControlOriginType=lambda" \
        --query OriginAccessControl.Id --output text)
fi
CP=$(aws cloudfront list-cache-policies --type custom --query "CachePolicyList.Items[?CachePolicy.CachePolicyConfig.Name=='$FN'].CachePolicy.Id | [0]" --output text)
if [ "$CP" = "None" ] || [ -z "$CP" ]; then
    CP=$(aws cloudfront create-cache-policy --cache-policy-config "{\"Name\":\"$FN\",\"MinTTL\":0,\"DefaultTTL\":300,\"MaxTTL\":3600,\"ParametersInCacheKeyAndForwardedToOrigin\":{\"EnableAcceptEncodingGzip\":false,\"EnableAcceptEncodingBrotli\":false,\"HeadersConfig\":{\"HeaderBehavior\":\"none\"},\"CookiesConfig\":{\"CookieBehavior\":\"none\"},\"QueryStringsConfig\":{\"QueryStringBehavior\":\"all\"}}}" \
        --query CachePolicy.Id --output text)
fi

# 5. Origin and /tnfs/* behavior on the distribution.
aws cloudfront get-distribution-config --id "$DIST_ID" > "$TMP/dist.json"
ETAG=$(python3 -c "import json;print(json.load(open('$TMP/dist.json'))['ETag'])")
python3 - "$TMP/dist.json" "$TMP/new.json" "$FN" "$URL_HOST" "$OAC" "$CP" <<'PY'
import json, sys
src, dst, fn, host, oac, cp = sys.argv[1:]
cfg = json.load(open(src))["DistributionConfig"]
origins = [o for o in cfg["Origins"]["Items"] if o["Id"] != fn]
origins.append({
    "Id": fn, "DomainName": host, "OriginPath": "", "OriginAccessControlId": oac,
    "CustomHeaders": {"Quantity": 0},
    "CustomOriginConfig": {"HTTPPort": 80, "HTTPSPort": 443, "OriginProtocolPolicy": "https-only",
                           "OriginSslProtocols": {"Quantity": 1, "Items": ["TLSv1.2"]},
                           "OriginReadTimeout": 30, "OriginKeepaliveTimeout": 5},
    "ConnectionAttempts": 3, "ConnectionTimeout": 10,
    "OriginShield": {"Enabled": False},
})
cfg["Origins"] = {"Quantity": len(origins), "Items": origins}
beh = [b for b in cfg.get("CacheBehaviors", {}).get("Items", []) if b["PathPattern"] != "/tnfs/*"]
beh.append({
    "PathPattern": "/tnfs/*", "TargetOriginId": fn, "ViewerProtocolPolicy": "redirect-to-https",
    "AllowedMethods": {"Quantity": 2, "Items": ["GET", "HEAD"],
                       "CachedMethods": {"Quantity": 2, "Items": ["GET", "HEAD"]}},
    "Compress": True, "CachePolicyId": cp,
    "OriginRequestPolicyId": "b689b0a8-53d0-40ab-baf2-68738e2966ac",   # AllViewerExceptHostHeader
    "SmoothStreaming": False, "FieldLevelEncryptionId": "",
    "LambdaFunctionAssociations": {"Quantity": 0}, "FunctionAssociations": {"Quantity": 0},
    "TrustedSigners": {"Enabled": False, "Quantity": 0}, "TrustedKeyGroups": {"Enabled": False, "Quantity": 0},
})
if "ResponseHeadersPolicyId" in cfg["DefaultCacheBehavior"]:
    beh[-1]["ResponseHeadersPolicyId"] = cfg["DefaultCacheBehavior"]["ResponseHeadersPolicyId"]
cfg["CacheBehaviors"] = {"Quantity": len(beh), "Items": beh}
json.dump(cfg, open(dst, "w"))
PY
aws cloudfront update-distribution --id "$DIST_ID" --if-match "$ETAG" \
    --distribution-config "file://$TMP/new.json" --query Distribution.Status --output text
echo "relay: function $FN, /tnfs/* on distribution $DIST_ID"
